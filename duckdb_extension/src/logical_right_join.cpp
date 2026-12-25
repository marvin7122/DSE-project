#include "logical_right_join.h"

#include <algorithm>  // std::ranges::all_of, std::ranges::find
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <iterator>   // std::ranges::distance
#include <ranges>     // std::views::drop, std::views::stride
#include <utility>    // std::move, std::swap

#include "duckdb/execution/column_binding_resolver.hpp"              // duckdb::ColumnBindingResolver
#include "duckdb/execution/physical_plan_generator.hpp"              // duckdb::PhysicalPlanGenerator
#include "duckdb/planner/expression/bound_columnref_expression.hpp"  // duckdb::BoundColumnRefExpression
#include "duckdb/planner/expression/bound_reference_expression.hpp"  // duckdb::BoundReferenceExpression
#include "key_types.h"                                               // dse::is_supported_key_type
#include "tuple_values.h"                                            // dse::fits_into_payload

namespace dse {

namespace {

//______________________________________________________________________________________
// Return whether `condition` compares two columns of the same supported type.
bool compares_supported_columns(const duckdb::JoinCondition& condition) {
  if (!condition.IsComparison()) {
    return false;
  }
  const duckdb::Expression& probe_value = condition.GetLHS();
  const duckdb::Expression& build_value = condition.GetRHS();
  return probe_value.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF &&
         build_value.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF &&
         probe_value.GetReturnType() == build_value.GetReturnType() &&
         is_supported_key_type(build_value.GetReturnType().InternalType());
}

//______________________________________________________________________________________
// Return whether `condition` asks for equal keys, in one of the two ways that `NullKeys` represents.
bool is_key_condition(const duckdb::JoinCondition& condition) {
  return compares_supported_columns(condition) &&
         (condition.GetComparisonType() == duckdb::ExpressionType::COMPARE_EQUAL ||
          condition.GetComparisonType() == duckdb::ExpressionType::COMPARE_NOT_DISTINCT_FROM);
}

//______________________________________________________________________________________
// Return what `condition` does with NULL if it asks for different values, or else nothing.
std::optional<NullComparison> find_null_comparison(const duckdb::JoinCondition& condition) {
  if (!compares_supported_columns(condition)) {
    return std::nullopt;
  }
  switch (condition.GetComparisonType()) {
    case duckdb::ExpressionType::COMPARE_NOTEQUAL:
      return NullComparison::kNeverMatches;
    case duckdb::ExpressionType::COMPARE_DISTINCT_FROM:
      return NullComparison::kIsValue;
    default:
      return std::nullopt;
  }
}

//______________________________________________________________________________________
// Return the index of the condition on the keys if the other condition, if there is one, asks for different values, or
// else nothing. DuckDB puts the condition on the keys first only after the optimizer, when it creates its own join.
std::optional<std::size_t> find_key_condition(const duckdb::vector<duckdb::JoinCondition>& conditions) {
  if (conditions.size() == 1 && is_key_condition(conditions[0])) {
    return 0;
  }
  if (conditions.size() == 2) {
    for (const std::size_t key_index : {std::size_t{0}, std::size_t{1}}) {
      if (is_key_condition(conditions[key_index]) && find_null_comparison(conditions[1 - key_index]).has_value()) {
        return key_index;
      }
    }
  }
  return std::nullopt;
}

}  // namespace

//______________________________________________________________________________________________________________________
bool can_use_right_join(duckdb::LogicalComparisonJoin& join) {
  const bool is_right_join =
      join.join_type == duckdb::JoinType::RIGHT_SEMI || join.join_type == duckdb::JoinType::RIGHT_ANTI;
  return is_right_join && join.duplicate_eliminated_columns.empty() && find_key_condition(join.conditions).has_value();
}

//______________________________________________________________________________________________________________________
LogicalRightJoin::LogicalRightJoin(duckdb::LogicalComparisonJoin& join)
    : join_type_{join.join_type},
      build_projection_{join.right_projection_map},
      scan_filters_{std::move(join.filter_pushdown)} {
  assert(can_use_right_join(join) && "LogicalRightJoin got a join that it cannot compute.");
  if (find_key_condition(join.conditions) == 1) {
    std::swap(join.conditions[0], join.conditions[1]);
    // The filters name their conditions by the old index.
    scan_filters_ = nullptr;
  }
  if (join.conditions[0].GetComparisonType() == duckdb::ExpressionType::COMPARE_NOT_DISTINCT_FROM) {
    null_keys_ = NullKeys::kMatchEachOther;
  }
  if (join.conditions.size() == 2) {
    difference_ = find_null_comparison(join.conditions[1]);
  }
  children = std::move(join.children);
  for (duckdb::JoinCondition& condition : join.conditions) {
    expressions.push_back(std::move(condition.LeftReference()));
    expressions.push_back(std::move(condition.RightReference()));
  }
  if (join.has_estimated_cardinality) {
    SetEstimatedCardinality(join.estimated_cardinality);
  }
}

//______________________________________________________________________________________________________________________
void LogicalRightJoin::ResolveTypes() { types = MapTypes(children[1]->types, build_projection_); }

//______________________________________________________________________________________________________________________
duckdb::vector<duckdb::ColumnBinding> LogicalRightJoin::GetColumnBindings() {
  return MapBindings(children[1]->GetColumnBindings(), build_projection_);
}

//______________________________________________________________________________________________________________________
void LogicalRightJoin::ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                                             duckdb::vector<duckdb::ColumnBinding>& bindings) {
  // The columns are resolved against their own side, so they are visited directly after this side.
  resolver.VisitOperator(*children[0]);
  for (duckdb::unique_ptr<duckdb::Expression>& probe_column : expressions | std::views::stride(2)) {
    resolver.VisitExpression(&probe_column);
  }
  resolver.VisitOperator(*children[1]);
  for (duckdb::unique_ptr<duckdb::Expression>& build_column :
       expressions | std::views::drop(1) | std::views::stride(2)) {
    resolver.VisitExpression(&build_column);
  }
  bindings = GetColumnBindings();
}

//______________________________________________________________________________________________________________________
duckdb::PhysicalOperator& LogicalRightJoin::CreatePlan(duckdb::ClientContext& /*context*/,
                                                       duckdb::PhysicalPlanGenerator& planner) {
  duckdb::PhysicalOperator& probe_side = planner.CreatePlan(*children[0]);
  duckdb::PhysicalOperator& build_side = planner.CreatePlan(*children[1]);
  const auto get_column = [this](std::size_t expression_index) {
    return expressions[expression_index]->Cast<duckdb::BoundReferenceExpression>().Index();
  };
  duckdb::vector<duckdb::JoinCondition> conditions{};
  conditions.emplace_back(expressions[0]->Copy(), expressions[1]->Copy(), duckdb::ExpressionType::COMPARE_EQUAL);
  duckdb::vector<duckdb::idx_t> output_columns = duckdb::PhysicalJoin::FillProjectionMap(build_side, build_projection_);
  // The build tuples hold the columns of the result and of the second condition, each once, if they have the space.
  duckdb::vector<duckdb::idx_t> value_columns = output_columns;
  if (difference_.has_value() && std::ranges::find(value_columns, get_column(3)) == value_columns.end()) {
    value_columns.push_back(get_column(3));
  }
  constexpr std::size_t kLargestValueCount = 3;
  const bool fits_into_tuple =
      value_columns.size() <= kLargestValueCount && std::ranges::all_of(types, [](const duckdb::LogicalType& type) {
        return fits_into_payload(type.InternalType());
      });
  RightJoinColumns join_columns{
      .probe_key_column = get_column(0), .build_key_column = get_column(1), .null_keys = null_keys_};
  if (fits_into_tuple) {
    join_columns.output = OutputFromValues{.column_count = output_columns.size()};
    join_columns.value_columns = std::move(value_columns);
  } else {
    join_columns.output = OutputFromRows{.build_columns = std::move(output_columns)};
    if (difference_.has_value()) {
      join_columns.value_columns.push_back(get_column(3));
    }
  }
  if (difference_.has_value()) {
    const auto compared_value = std::ranges::find(join_columns.value_columns, get_column(3));
    const auto place = std::ranges::distance(join_columns.value_columns.begin(), compared_value);
    join_columns.difference =
        DifferentValues{.probe_column = get_column(2),
                        .build_column = get_column(3),
                        .value_index = join_columns.get_first_value_index() + static_cast<std::size_t>(place),
                        .null_comparison = *difference_};
    conditions.emplace_back(expressions[2]->Copy(), expressions[3]->Copy(),
                            *difference_ == NullComparison::kIsValue ? duckdb::ExpressionType::COMPARE_DISTINCT_FROM
                                                                     : duckdb::ExpressionType::COMPARE_NOTEQUAL);
  }
  if (null_keys_ == NullKeys::kMatchEachOther) {
    // The filters would remove the rows of the probe side whose key is NULL.
    scan_filters_ = nullptr;
  }
  return planner.Make<PhysicalRightJoin>(*this, join_type_,
                                         JoinSides{.probe_side = probe_side, .build_side = build_side},
                                         std::move(join_columns), std::move(conditions), std::move(scan_filters_));
}

}  // namespace dse
