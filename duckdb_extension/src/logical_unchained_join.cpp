#include "logical_unchained_join.h"

#include <algorithm>  // std::ranges::all_of
#include <cassert>    // assert
#include <ranges>     // std::views::chunk, std::views::drop, std::views::stride, std::views::zip
#include <utility>    // std::move
#include <vector>     // std::vector

#include "column_ranges.h"                                           // dse::find_build_ranges
#include "duckdb/execution/column_binding_resolver.hpp"              // duckdb::ColumnBindingResolver
#include "duckdb/execution/physical_plan_generator.hpp"              // duckdb::PhysicalPlanGenerator
#include "duckdb/planner/expression/bound_reference_expression.hpp"  // duckdb::BoundReferenceExpression
#include "key_types.h"                                               // dse::is_supported_key_type
#include "physical_unchained_join.h"                                 // dse::plan_unchained_join

namespace dse {

namespace {

//______________________________________________________________________________________
// Return whether `condition` compares two columns of the same supported type with `=`.
bool is_supported_condition(const duckdb::JoinCondition& condition) {
  if (!condition.IsComparison() || condition.GetComparisonType() != duckdb::ExpressionType::COMPARE_EQUAL) {
    return false;
  }
  const duckdb::Expression& probe_key = condition.GetLHS();
  const duckdb::Expression& build_key = condition.GetRHS();
  return probe_key.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF &&
         build_key.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF &&
         probe_key.GetReturnType() == build_key.GetReturnType() &&
         is_supported_key_type(build_key.GetReturnType().InternalType());
}

}  // namespace

//______________________________________________________________________________________________________________________
bool can_use_unchained_join(const duckdb::LogicalComparisonJoin& join) {
  // Nothing is assumed about the argument: every join of a DuckDB plan is legal.
  const bool is_supported_type = join.join_type == duckdb::JoinType::INNER || join.join_type == duckdb::JoinType::SEMI;
  if (!is_supported_type || join.conditions.empty() || !join.duplicate_eliminated_columns.empty()) {
    return false;
  }
  return std::ranges::all_of(join.conditions, is_supported_condition) && choose_key_parts(join.conditions).has_value();
}

//______________________________________________________________________________________________________________________
LogicalUnchainedJoin::LogicalUnchainedJoin(duckdb::ClientContext& context, duckdb::LogicalComparisonJoin& join,
                                           RangeSource range_source)
    : join_type_{join.join_type},
      probe_projection_{join.left_projection_map},
      build_projection_{join.right_projection_map},
      scan_filters_{std::move(join.filter_pushdown)},
      // NOLINTNEXTLINE(bugprone-unchecked-optional-access): `can_use_unchained_join` has checked it.
      key_parts_{choose_key_parts(join.conditions).value()} {
  assert(can_use_unchained_join(join) && "LogicalUnchainedJoin got a join that it cannot compute.");
  children = std::move(join.children);
  for (duckdb::JoinCondition& condition : join.conditions) {
    expressions.push_back(std::move(condition.LeftReference()));
    expressions.push_back(std::move(condition.RightReference()));
  }
  // The bindings of the build side are only known here, before the columns are resolved to positions.
  if (join_type_ == duckdb::JoinType::INNER) {
    build_ranges_ = find_build_ranges(context, *children[1], range_source);
    build_row_bound_ = find_row_bound(context, *children[1], range_source);
  }
  if (join.has_estimated_cardinality) {
    SetEstimatedCardinality(join.estimated_cardinality);
  }
}

//______________________________________________________________________________________________________________________
void LogicalUnchainedJoin::ResolveTypes() {
  types = MapTypes(children[0]->types, probe_projection_);
  if (join_type_ == duckdb::JoinType::SEMI) {
    return;
  }
  const auto build_types = MapTypes(children[1]->types, build_projection_);
  types.insert(types.end(), build_types.begin(), build_types.end());
}

//______________________________________________________________________________________________________________________
duckdb::vector<duckdb::ColumnBinding> LogicalUnchainedJoin::GetColumnBindings() {
  auto bindings = MapBindings(children[0]->GetColumnBindings(), probe_projection_);
  if (join_type_ == duckdb::JoinType::SEMI) {
    return bindings;
  }
  const auto build_bindings = MapBindings(children[1]->GetColumnBindings(), build_projection_);
  bindings.insert(bindings.end(), build_bindings.begin(), build_bindings.end());
  return bindings;
}

//______________________________________________________________________________________________________________________
void LogicalUnchainedJoin::ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                                                 duckdb::vector<duckdb::ColumnBinding>& bindings) {
  // The keys are resolved against the columns of their own side, so they are visited directly after this side.
  resolver.VisitOperator(*children[0]);
  for (duckdb::unique_ptr<duckdb::Expression>& probe_key : expressions | std::views::stride(2)) {
    resolver.VisitExpression(&probe_key);
  }
  resolver.VisitOperator(*children[1]);
  for (duckdb::unique_ptr<duckdb::Expression>& build_key : expressions | std::views::drop(1) | std::views::stride(2)) {
    resolver.VisitExpression(&build_key);
  }
  bindings = GetColumnBindings();
}

//______________________________________________________________________________________________________________________
duckdb::PhysicalOperator& LogicalUnchainedJoin::CreatePlan(duckdb::ClientContext& /*context*/,
                                                           duckdb::PhysicalPlanGenerator& planner) {
  duckdb::PhysicalOperator& probe_side = planner.CreatePlan(*children[0]);
  duckdb::PhysicalOperator& build_side = planner.CreatePlan(*children[1]);
  std::vector<KeyColumn> key_columns{};
  duckdb::vector<duckdb::JoinCondition> conditions{};
  for (const auto& [key_part, keys] : std::views::zip(key_parts_, expressions | std::views::chunk(2))) {
    key_columns.push_back(KeyColumn{.probe_column = keys[0]->Cast<duckdb::BoundReferenceExpression>().Index(),
                                    .build_column = keys[1]->Cast<duckdb::BoundReferenceExpression>().Index(),
                                    .part = key_part});
    conditions.emplace_back(keys[0]->Copy(), keys[1]->Copy(), duckdb::ExpressionType::COMPARE_EQUAL);
  }
  const JoinColumns join_columns{
      .key_columns = std::move(key_columns),
      .probe_output_columns = duckdb::PhysicalJoin::FillProjectionMap(probe_side, probe_projection_),
      .build_output_columns = join_type_ == duckdb::JoinType::SEMI
                                  ? duckdb::vector<duckdb::idx_t>{}
                                  : duckdb::PhysicalJoin::FillProjectionMap(build_side, build_projection_)};
  return plan_unchained_join(planner, *this, join_type_, JoinSides{.probe_side = probe_side, .build_side = build_side},
                             join_columns, std::move(conditions), std::move(scan_filters_),
                             BuildStatistics{.ranges = build_ranges_, .row_bound = build_row_bound_});
}

}  // namespace dse
