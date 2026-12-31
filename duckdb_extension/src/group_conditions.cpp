#include "group_conditions.h"

#include <algorithm>   // std::ranges::any_of
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <cstdint>     // std::int64_t
#include <functional>  // std::cref, std::reference_wrapper
#include <optional>    // std::optional
#include <utility>     // std::move

#include "duckdb/planner/expression/bound_columnref_expression.hpp"   // duckdb::BoundColumnRefExpression
#include "duckdb/planner/expression/bound_comparison_expression.hpp"  // duckdb::BoundComparisonExpression
#include "duckdb/planner/expression/bound_constant_expression.hpp"    // duckdb::BoundConstantExpression
#include "duckdb/planner/expression/bound_function_expression.hpp"    // duckdb::BoundFunctionExpression

namespace dse {

namespace {

//______________________________________________________________________________________
// Return the comparison of `type`, or nothing for a comparison that treats NULL as a value.
std::optional<GroupComparison> find_comparison(duckdb::ExpressionType type) {
  switch (type) {
    case duckdb::ExpressionType::COMPARE_EQUAL:
      return GroupComparison::kEqual;
    case duckdb::ExpressionType::COMPARE_NOTEQUAL:
      return GroupComparison::kNotEqual;
    case duckdb::ExpressionType::COMPARE_LESSTHAN:
      return GroupComparison::kLess;
    case duckdb::ExpressionType::COMPARE_LESSTHANOREQUALTO:
      return GroupComparison::kLessOrEqual;
    case duckdb::ExpressionType::COMPARE_GREATERTHAN:
      return GroupComparison::kGreater;
    case duckdb::ExpressionType::COMPARE_GREATERTHANOREQUALTO:
      return GroupComparison::kGreaterOrEqual;
    default:
      return std::nullopt;
  }
}

//______________________________________________________________________________________
// Return the number of the function of `aggregate` whose result `expression` is, unchanged, above `projections`, or
// nothing if it is something else.
std::optional<std::size_t> find_function_index(
    const duckdb::Expression& expression,
    std::span<const std::reference_wrapper<const duckdb::LogicalProjection>> projections,
    const duckdb::LogicalAggregate& aggregate) {
  if (expression.GetExpressionClass() != duckdb::ExpressionClass::BOUND_COLUMN_REF) {
    return std::nullopt;
  }
  const auto& column = expression.Cast<duckdb::BoundColumnRefExpression>();
  if (column.Depth() != 0) {
    return std::nullopt;
  }
  duckdb::ColumnBinding binding = column.Binding();
  for (const duckdb::LogicalProjection& projection : projections) {
    if (binding.table_index != projection.table_index) {
      return std::nullopt;
    }
    const duckdb::Expression& source = *projection.expressions[binding.column_index];
    if (source.GetExpressionClass() != duckdb::ExpressionClass::BOUND_COLUMN_REF) {
      return std::nullopt;
    }
    binding = source.Cast<duckdb::BoundColumnRefExpression>().Binding();
  }
  if (binding.table_index != aggregate.aggregate_index) {
    return std::nullopt;
  }
  return binding.column_index.GetIndex();
}

//______________________________________________________________________________________
// Return the column of the state if `compared` is `finalize(state)` and the integers of the state are those of
// `compared`, or else nothing.
// DuckDB's aggregate reuse optimizer passes a result of an aggregation on as a state and finalizes it in the filter
// above (TPC-H query 18). The dense aggregation computes only `sum` and `count` in 64 or 128 bits, and the state of
// both is the result itself: the integer, or NULL for the sum of no value. Finalizing a sum of DECIMAL also checks that
// it fits into 38 digits, which a sum of at most 64-bit values always does. A state of another width than the result,
// as `sum_no_overflow` would have, is not looked through.
std::optional<std::reference_wrapper<const duckdb::Expression>> find_finalized_state(
    const duckdb::Expression& compared) {
  if (compared.GetExpressionClass() != duckdb::ExpressionClass::BOUND_FUNCTION) {
    return std::nullopt;
  }
  const auto& function = compared.Cast<duckdb::BoundFunctionExpression>();
  if (function.Function().GetName() != "finalize" || function.GetChildren().size() != 1) {
    return std::nullopt;
  }
  const duckdb::Expression& state = *function.GetChildren()[0];
  if (!state.GetReturnType().IsAggregateState() ||
      state.GetReturnType().InternalType() != compared.GetReturnType().InternalType()) {
    return std::nullopt;
  }
  return std::cref(state);
}

//______________________________________________________________________________________
// Return the unscaled integer of `value`, or nothing if it is NULL or not stored in 64 or 128 bits, as the results of
// the dense aggregation are.
std::optional<duckdb::hugeint_t> find_bound(const duckdb::Value& value) {
  if (value.IsNull()) {
    return std::nullopt;
  }
  switch (value.type().InternalType()) {
    case duckdb::PhysicalType::INT64:
      return duckdb::hugeint_t{value.GetValueUnsafe<std::int64_t>()};
    case duckdb::PhysicalType::INT128:
      return value.GetValueUnsafe<duckdb::hugeint_t>();
    default:
      return std::nullopt;
  }
}

//______________________________________________________________________________________
// Return the condition on a group that is equal to `expression`, or nothing if there is none. `projections` and
// `aggregate` as in `take_group_conditions`.
std::optional<GroupCondition> find_condition(
    const duckdb::Expression& expression,
    std::span<const std::reference_wrapper<const duckdb::LogicalProjection>> projections,
    const duckdb::LogicalAggregate& aggregate) {
  if (!duckdb::BoundComparisonExpression::IsComparison(expression)) {
    return std::nullopt;
  }
  const std::optional<GroupComparison> comparison = find_comparison(expression.GetExpressionType());
  if (!comparison.has_value()) {
    return std::nullopt;
  }
  const auto& function = expression.Cast<duckdb::BoundFunctionExpression>();
  const duckdb::Expression& result = duckdb::BoundComparisonExpression::Left(function);
  const duckdb::Expression& constant = duckdb::BoundComparisonExpression::Right(function);
  // DuckDB's optimizer puts a constant on the right side. A cast on either side changes the type or the scale, so that
  // the unscaled integers could not be compared.
  if (constant.GetExpressionClass() != duckdb::ExpressionClass::BOUND_CONSTANT ||
      result.GetReturnType() != constant.GetReturnType()) {
    return std::nullopt;
  }
  const std::optional<std::reference_wrapper<const duckdb::Expression>> state = find_finalized_state(result);
  const std::optional<std::size_t> function_index =
      find_function_index(state.has_value() ? state->get() : result, projections, aggregate);
  const std::optional<duckdb::hugeint_t> bound =
      find_bound(constant.Cast<duckdb::BoundConstantExpression>().GetValue());
  if (!function_index.has_value() || !bound.has_value()) {
    return std::nullopt;
  }
  return GroupCondition{.function_index = *function_index, .comparison = *comparison, .bound = *bound};
}

}  // namespace

//______________________________________________________________________________________________________________________
std::vector<GroupCondition> take_group_conditions(
    duckdb::LogicalFilter& filter, std::span<const std::reference_wrapper<const duckdb::LogicalProjection>> projections,
    const duckdb::LogicalAggregate& aggregate) {
  // The elements of `expressions` are joined by AND, and so are the parts of an element after this call.
  filter.SplitPredicates();
  // A condition that moves is tested first, and the ones that stay see only the groups that pass it. One that is
  // volatile or that can throw must see the groups that it sees without the extension, so then nothing moves.
  if (std::ranges::any_of(filter.expressions, [&](const duckdb::unique_ptr<duckdb::Expression>& expression) {
        return (expression->IsVolatile() || expression->CanThrow()) &&
               !find_condition(*expression, projections, aggregate).has_value();
      })) {
    return {};
  }
  std::vector<GroupCondition> conditions{};
  duckdb::vector<duckdb::unique_ptr<duckdb::Expression>> remaining_expressions{};
  for (duckdb::unique_ptr<duckdb::Expression>& expression : filter.expressions) {
    const std::optional<GroupCondition> condition = find_condition(*expression, projections, aggregate);
    if (condition.has_value()) {
      conditions.push_back(*condition);
    } else {
      remaining_expressions.push_back(std::move(expression));
    }
  }
  filter.expressions = std::move(remaining_expressions);
  return conditions;
}

}  // namespace dse
