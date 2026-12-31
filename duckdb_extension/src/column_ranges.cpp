#include "column_ranges.h"

#include <algorithm>  // std::ranges::any_of, std::ranges::find
#include <cstdint>    // std::uint64_t
#include <limits>     // std::numeric_limits
#include <ranges>     // std::views::zip

#include "duckdb/planner/expression/bound_cast_expression.hpp"       // duckdb::BoundCastExpression
#include "duckdb/planner/expression/bound_columnref_expression.hpp"  // duckdb::BoundColumnRefExpression
#include "duckdb/planner/expression/bound_function_expression.hpp"   // duckdb::BoundFunctionExpression
#include "duckdb/planner/operator/logical_aggregate.hpp"             // duckdb::LogicalAggregate
#include "duckdb/planner/operator/logical_get.hpp"                   // duckdb::LogicalGet
#include "duckdb/planner/operator/logical_projection.hpp"            // duckdb::LogicalProjection
#include "key_packing.h"                                             // dse::find_statistics_range
#include "key_types.h"                                               // dse::is_supported_key_type

namespace dse {

namespace {

//______________________________________________________________________________________
// Return the values of the column `binding` of the scan `get` by the statistics of its source, or nothing.
std::optional<ValueRange> find_scan_range(duckdb::ClientContext& context, duckdb::LogicalGet& get,
                                          const duckdb::ColumnBinding& binding) {
  const duckdb::ColumnIndex& column = get.GetColumnIndex(binding);
  duckdb::unique_ptr<duckdb::BaseStatistics> statistics{};
  // The same calls as in DuckDB's `StatisticsPropagator`.
  if (get.function.statistics_extended != nullptr) {
    duckdb::TableFunctionGetStatisticsInput input{get.bind_data.get(), column};
    statistics = get.function.statistics_extended(context, input);
  } else if (get.function.statistics != nullptr) {
    statistics = get.function.statistics(context, get.bind_data.get(), column.GetPrimaryIndex());
  }
  if (statistics == nullptr || !is_supported_key_type(statistics->GetType().InternalType())) {
    return std::nullopt;
  }
  return find_statistics_range(*statistics, statistics->GetType().InternalType());
}

//______________________________________________________________________________________
// Return all values of the physical type `type` if it is an integer type or `BOOL`, and else nothing.
std::optional<ValueRange> find_type_range(duckdb::PhysicalType type) {
  if (type == duckdb::PhysicalType::BOOL) {
    return ValueRange{.smallest_value = 0, .span = 1};
  }
  if (!is_supported_key_type(type)) {
    return std::nullopt;
  }
  ValueRange range{};
  call_with_key_type(type, [&range]<typename T>() {
    // A negative number keeps its sign bits, as the payload of a value does.
    // NOLINTNEXTLINE(bugprone-signed-char-misuse)
    const auto smallest_value = static_cast<std::uint64_t>(std::numeric_limits<T>::min());
    range = ValueRange{.smallest_value = smallest_value,
                       .span = static_cast<std::uint64_t>(std::numeric_limits<T>::max()) - smallest_value};
  });
  return range;
}

//______________________________________________________________________________________
// Return the values of a column that an operator passes on; see the definition below. Declared here, because an
// expression and a column can refer to each other.
std::optional<ValueRange> find_column_range(duckdb::ClientContext& context, duckdb::LogicalOperator& plan,
                                            const duckdb::ColumnBinding& binding);

//______________________________________________________________________________________
// Return the values that `expression` over the columns of `input_plan` can have, if it passes on a column: as it is or
// through casts between integer types. These casts keep every number, so the values are the ones of the column, and
// without statistics all values of its type. Return nothing for every other expression.
std::optional<ValueRange> find_expression_range(duckdb::ClientContext& context, duckdb::LogicalOperator& input_plan,
                                                const duckdb::Expression& expression) {
  std::optional<ValueRange> source_range{};
  if (expression.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF) {
    source_range =
        find_column_range(context, input_plan, expression.Cast<duckdb::BoundColumnRefExpression>().Binding());
  } else if (duckdb::BoundCastExpression::IsCast(expression)) {
    const auto& cast = expression.Cast<duckdb::BoundFunctionExpression>();
    const duckdb::Expression& child = duckdb::BoundCastExpression::Child(cast);
    if (!duckdb::BoundCastExpression::IsDefaultCast(cast) || !child.GetReturnType().IsIntegral() ||
        !expression.GetReturnType().IsIntegral()) {
      return std::nullopt;
    }
    source_range = find_expression_range(context, input_plan, child);
  } else {
    return std::nullopt;
  }
  return source_range.or_else([&expression] { return find_type_range(expression.GetReturnType().InternalType()); });
}

//______________________________________________________________________________________
// Return the values of the column `binding` of the result of `plan` by the statistics of the table column that it
// passes on, or nothing if it is computed or if there are no statistics. Operators between the scan and the result only
// remove rows, repeat rows or add NULL, so the values stay inside of the range of the table column.
std::optional<ValueRange> find_column_range(duckdb::ClientContext& context, duckdb::LogicalOperator& plan,
                                            const duckdb::ColumnBinding& binding) {
  if (plan.type == duckdb::LogicalOperatorType::LOGICAL_GET) {
    auto& get = plan.Cast<duckdb::LogicalGet>();
    if (get.table_index == binding.table_index) {
      return find_scan_range(context, get, binding);
    }
  }
  if (plan.type == duckdb::LogicalOperatorType::LOGICAL_PROJECTION) {
    const auto& projection = plan.Cast<duckdb::LogicalProjection>();
    if (projection.table_index == binding.table_index) {
      return find_expression_range(context, *plan.children.front(),
                                   *projection.expressions[binding.column_index.GetIndex()]);
    }
  }
  if (plan.type == duckdb::LogicalOperatorType::LOGICAL_AGGREGATE_AND_GROUP_BY) {
    const auto& aggregate = plan.Cast<duckdb::LogicalAggregate>();
    if (aggregate.group_index == binding.table_index) {
      return find_expression_range(context, *plan.children.front(), *aggregate.groups[binding.column_index.GetIndex()]);
    }
  }
  // An operator passes a column of a child on under the same binding.
  for (const duckdb::unique_ptr<duckdb::LogicalOperator>& child : plan.children) {
    const duckdb::vector<duckdb::ColumnBinding> child_bindings = child->GetColumnBindings();
    if (std::ranges::find(child_bindings, binding) != child_bindings.end()) {
      return find_column_range(context, *child, binding);
    }
  }
  return std::nullopt;
}

//______________________________________________________________________________________
// Return whether an operator of `plan` changes the rows of a table.
bool changes_tables(const duckdb::LogicalOperator& plan) {
  return plan.type == duckdb::LogicalOperatorType::LOGICAL_INSERT ||
         plan.type == duckdb::LogicalOperatorType::LOGICAL_UPDATE ||
         plan.type == duckdb::LogicalOperatorType::LOGICAL_DELETE ||
         plan.type == duckdb::LogicalOperatorType::LOGICAL_MERGE_INTO ||
         std::ranges::any_of(plan.children, [](const duckdb::unique_ptr<duckdb::LogicalOperator>& child) {
           return changes_tables(*child);
         });
}

}  // namespace

//______________________________________________________________________________________________________________________
RangeSource choose_range_source(const duckdb::LogicalOperator& plan) {
  const bool is_common_table_expression = plan.type == duckdb::LogicalOperatorType::LOGICAL_MATERIALIZED_CTE ||
                                          plan.type == duckdb::LogicalOperatorType::LOGICAL_RECURSIVE_CTE;
  // The first child of a common table expression computes its rows.
  if (is_common_table_expression && !plan.children.empty() && changes_tables(*plan.children.front())) {
    return RangeSource::kTypes;
  }
  const bool is_outdated_below =
      std::ranges::any_of(plan.children, [](const duckdb::unique_ptr<duckdb::LogicalOperator>& child) {
        return choose_range_source(*child) == RangeSource::kTypes;
      });
  if (is_outdated_below) {
    return RangeSource::kTypes;
  }
  return changes_tables(plan) ? RangeSource::kWritingQuery : RangeSource::kTablesAndTypes;
}

//______________________________________________________________________________________________________________________
std::vector<std::optional<ValueRange>> find_build_ranges(duckdb::ClientContext& context,
                                                         duckdb::LogicalOperator& build_side, RangeSource source) {
  build_side.ResolveOperatorTypes();
  const duckdb::vector<duckdb::ColumnBinding> bindings = build_side.GetColumnBindings();
  std::vector<std::optional<ValueRange>> ranges{};
  ranges.reserve(bindings.size());
  for (const auto& [binding, type] : std::views::zip(bindings, build_side.types)) {
    std::optional<ValueRange> range = find_type_range(type.InternalType());
    if (range.has_value() && source != RangeSource::kTypes) {
      range = find_column_range(context, build_side, binding).or_else([&range] { return range; });
    }
    ranges.push_back(range);
  }
  return ranges;
}

//______________________________________________________________________________________________________________________
std::optional<std::uint64_t> find_row_bound(duckdb::ClientContext& context, duckdb::LogicalOperator& plan,
                                            RangeSource source) {
  if (source != RangeSource::kTablesAndTypes) {
    return std::nullopt;
  }
  if (plan.type == duckdb::LogicalOperatorType::LOGICAL_FILTER ||
      plan.type == duckdb::LogicalOperatorType::LOGICAL_PROJECTION) {
    return find_row_bound(context, *plan.children.front(), source);
  }
  if (plan.type != duckdb::LogicalOperatorType::LOGICAL_GET) {
    return std::nullopt;
  }
  auto& get = plan.Cast<duckdb::LogicalGet>();
  // Only the scan of a DuckDB table: `TableScanCardinality` counts all rows of the table, also deleted ones, and the
  // rows that this transaction added. Rows that others commit later are not visible to it. What the functions of other
  // sources call their largest cardinality is not checked.
  if (get.function.GetName().GetIdentifierName() != "seq_scan" || get.function.cardinality == nullptr ||
      !get.children.empty()) {
    return std::nullopt;
  }
  const duckdb::unique_ptr<duckdb::NodeStatistics> statistics = get.function.cardinality(context, get.bind_data.get());
  if (statistics == nullptr || !statistics->has_max_cardinality) {
    return std::nullopt;
  }
  return statistics->max_cardinality;
}

}  // namespace dse
