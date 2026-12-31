#include "logical_dense_aggregate.h"

#include <algorithm>  // std::ranges::all_of
#include <cassert>    // assert
#include <cstdint>    // std::uint64_t
#include <optional>   // std::optional
#include <utility>    // std::move

#include "duckdb/execution/column_binding_resolver.hpp"                  // duckdb::ColumnBindingResolver
#include "duckdb/execution/operator/projection/physical_projection.hpp"  // duckdb::PhysicalProjection
#include "duckdb/execution/physical_plan_generator.hpp"                  // duckdb::PhysicalPlanGenerator
#include "duckdb/planner/expression/bound_aggregate_expression.hpp"      // duckdb::BoundAggregateExpression
#include "duckdb/storage/statistics/numeric_stats.hpp"                   // duckdb::NumericStats
#include "key_types.h"  // dse::call_with_key_type, dse::is_supported_key_type

namespace dse {

namespace {

// With fewer possible keys, the threads would write to the same cache lines, and DuckDB's own table fits into the
// cache.
constexpr std::uint64_t kSmallestSpan = std::uint64_t{1} << 16U;

// The largest number of possible keys per estimated input row. Beyond it, most of the memory would stay unused.
constexpr std::uint64_t kKeysPerRow = 4;

// The largest span, so that a wrong estimate cannot ask for more than 16 GiB per function.
constexpr std::uint64_t kLargestSpan = std::uint64_t{1} << 30U;

//______________________________________________________________________________________
// Return the key of `aggregate` as column 0, or nothing if its range is not known.
std::optional<DenseGroupKey> find_group_key(const duckdb::LogicalAggregate& aggregate) {
  if (aggregate.groups.size() != 1 || aggregate.group_stats.size() != 1 || aggregate.group_stats[0] == nullptr) {
    return std::nullopt;
  }
  const duckdb::PhysicalType key_type = aggregate.groups[0]->GetReturnType().InternalType();
  const duckdb::BaseStatistics& statistics = *aggregate.group_stats[0];
  if (!is_supported_key_type(key_type) || statistics.GetType().InternalType() != key_type ||
      !duckdb::NumericStats::HasMinMax(statistics)) {
    return std::nullopt;
  }
  std::optional<DenseGroupKey> key{};
  call_with_key_type(key_type, [&key, &statistics]<typename T>() {
    const T smallest_value = duckdb::NumericStats::GetMin<T>(statistics);
    const T largest_value = duckdb::NumericStats::GetMax<T>(statistics);
    if (smallest_value <= largest_value) {
      // Negative numbers keep their sign bits, so the difference is right for signed types as well.
      // NOLINTNEXTLINE(bugprone-signed-char-misuse)
      const auto smallest_key = static_cast<std::uint64_t>(smallest_value);
      // NOLINTNEXTLINE(bugprone-signed-char-misuse)
      const std::uint64_t span = static_cast<std::uint64_t>(largest_value) - smallest_key;
      key = DenseGroupKey{.column = 0, .smallest_value = smallest_key, .span = span};
    }
  });
  return key;
}

//______________________________________________________________________________________
// Return the function that computes `expression` with its argument in `argument_column`, or nothing if there is none.
std::optional<DenseAggregateFunction> find_function(const duckdb::Expression& expression,
                                                    duckdb::idx_t argument_column) {
  if (expression.GetExpressionClass() != duckdb::ExpressionClass::BOUND_AGGREGATE) {
    return std::nullopt;
  }
  const auto& aggregate = expression.Cast<duckdb::BoundAggregateExpression>();
  if (aggregate.IsDistinct() || aggregate.GetFilter() != nullptr || aggregate.GetOrderBys() != nullptr) {
    return std::nullopt;
  }
  const auto& name = aggregate.Function().GetName();
  const auto& arguments = aggregate.GetChildren();
  const duckdb::PhysicalType result_type = aggregate.GetReturnType().InternalType();
  if (name == "count_star" && arguments.empty() && result_type == duckdb::PhysicalType::INT64) {
    return CountRows{};
  }
  if (arguments.size() != 1) {
    return std::nullopt;
  }
  if (name == "count" && result_type == duckdb::PhysicalType::INT64) {
    return CountValues{.column = argument_column};
  }
  const duckdb::PhysicalType argument_type = arguments[0]->GetReturnType().InternalType();
  if ((name == "sum" || name == "sum_no_overflow") && result_type == duckdb::PhysicalType::INT128 &&
      (argument_type == duckdb::PhysicalType::INT32 || argument_type == duckdb::PhysicalType::INT64)) {
    return SumValues{.column = argument_column};
  }
  return std::nullopt;
}

}  // namespace

//______________________________________________________________________________________________________________________
bool can_use_dense_aggregate(const duckdb::LogicalAggregate& aggregate) {
  if (aggregate.grouping_sets.size() > 1 || !aggregate.grouping_functions.empty()) {
    return false;
  }
  const std::optional<DenseGroupKey> key = find_group_key(aggregate);
  const duckdb::LogicalOperator& input = *aggregate.children[0];
  if (!key.has_value() || key->span < kSmallestSpan || key->span > kLargestSpan || !input.has_estimated_cardinality ||
      key->span / kKeysPerRow > input.estimated_cardinality) {
    return false;
  }
  return std::ranges::all_of(aggregate.expressions, [](const duckdb::unique_ptr<duckdb::Expression>& expression) {
    return find_function(*expression, 0).has_value();
  });
}

//______________________________________________________________________________________________________________________
LogicalDenseAggregate::LogicalDenseAggregate(duckdb::LogicalAggregate& aggregate,
                                             std::vector<GroupCondition> conditions)
    : group_index_{aggregate.group_index},
      aggregate_index_{aggregate.aggregate_index},
      // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the precondition includes that the key exists.
      key_{find_group_key(aggregate).value()},
      conditions_{std::move(conditions)} {
  assert(can_use_dense_aggregate(aggregate) && "LogicalDenseAggregate got an aggregation that it cannot compute.");
  result_types_.push_back(aggregate.groups[0]->GetReturnType());
  expressions.push_back(std::move(aggregate.groups[0]));
  for (const duckdb::unique_ptr<duckdb::Expression>& expression : aggregate.expressions) {
    result_types_.push_back(expression->GetReturnType());
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the precondition includes that the function exists.
    functions_.push_back(find_function(*expression, expressions.size()).value());
    for (duckdb::unique_ptr<duckdb::Expression>& argument :
         expression->Cast<duckdb::BoundAggregateExpression>().GetChildrenMutable()) {
      expressions.push_back(std::move(argument));
    }
  }
  children = std::move(aggregate.children);
  if (aggregate.has_estimated_cardinality) {
    SetEstimatedCardinality(aggregate.estimated_cardinality);
  }
}

//______________________________________________________________________________________________________________________
duckdb::vector<duckdb::ColumnBinding> LogicalDenseAggregate::GetColumnBindings() {
  duckdb::vector<duckdb::ColumnBinding> bindings{};
  bindings.emplace_back(group_index_, duckdb::ProjectionIndex{0});
  for (const duckdb::ProjectionIndex function_index : duckdb::ProjectionIndex::GetIndexes(functions_.size())) {
    bindings.emplace_back(aggregate_index_, function_index);
  }
  return bindings;
}

//______________________________________________________________________________________________________________________
void LogicalDenseAggregate::ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                                                  duckdb::vector<duckdb::ColumnBinding>& bindings) {
  resolver.VisitOperator(*children[0]);
  for (duckdb::unique_ptr<duckdb::Expression>& expression : expressions) {
    resolver.VisitExpression(&expression);
  }
  bindings = GetColumnBindings();
}

//______________________________________________________________________________________________________________________
duckdb::PhysicalOperator& LogicalDenseAggregate::CreatePlan(duckdb::ClientContext& /*context*/,
                                                            duckdb::PhysicalPlanGenerator& planner) {
  duckdb::PhysicalOperator& child = planner.CreatePlan(*children[0]);
  // The projection computes the key and the arguments, as in DuckDB's own aggregation.
  duckdb::vector<duckdb::LogicalType> input_types{};
  duckdb::vector<duckdb::unique_ptr<duckdb::Expression>> input_columns{};
  for (const duckdb::unique_ptr<duckdb::Expression>& expression : expressions) {
    input_types.push_back(expression->GetReturnType());
    input_columns.push_back(expression->Copy());
  }
  duckdb::PhysicalOperator& input = planner.Make<duckdb::PhysicalProjection>(
      std::move(input_types), std::move(input_columns), child.estimated_cardinality);
  input.children.push_back(child);
  return planner.Make<PhysicalDenseAggregate>(types, input, key_, functions_, conditions_, estimated_cardinality);
}

}  // namespace dse
