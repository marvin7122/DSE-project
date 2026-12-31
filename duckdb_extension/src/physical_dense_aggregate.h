#ifndef DSE_PHYSICAL_DENSE_AGGREGATE_H
#define DSE_PHYSICAL_DENSE_AGGREGATE_H

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint8_t, std::uint64_t
#include <variant>  // std::variant
#include <vector>   // std::vector

#include "duckdb.hpp"
#include "duckdb/execution/physical_operator.hpp"  // duckdb::PhysicalOperator

namespace dse {

// Represents `count(*)`.
struct CountRows {};

// Represents `count(column)`: the number of rows whose value is not NULL.
struct CountValues {
  duckdb::idx_t column{};  // The column in the input chunks.
};

// Represents `sum(column)`; the sum of no value is NULL.
struct SumValues {
  duckdb::idx_t column{};  // The column in the input chunks, a signed integer of 32 or 64 bits.
};

using DenseAggregateFunction = std::variant<CountRows, CountValues, SumValues>;

// Represents how the result of a function is compared with the bound of a `GroupCondition`.
enum class GroupComparison : std::uint8_t { kEqual, kNotEqual, kLess, kLessOrEqual, kGreater, kGreaterOrEqual };

// Represents the condition `result <comparison> bound` on the result of one function, as in `HAVING sum(x) > 300`. A
// group whose result is NULL does not meet the condition.
struct GroupCondition {
  std::size_t function_index{};  // The function among the functions of the operator.
  GroupComparison comparison{};  // The comparison, with the result on its left side.
  duckdb::hugeint_t bound{};     // The constant, in the unit of the result: a decimal is its unscaled integer.
};

// Represents the key of the groups and the numbers that it can be.
struct DenseGroupKey {
  duckdb::idx_t column{};          // The column in the input chunks, an integer.
  std::uint64_t smallest_value{};  // The smallest possible key, converted like a `JoinKey`.
  std::uint64_t span{};            // The distance of the largest possible key from the smallest.
};

//______________________________________________________________________________________________________________________
// Represents a `GROUP BY` on one integer key whose possible values are few. Every possible key has a place in the
// arrays of the results, so the operator needs neither a hash nor a search for the group. All threads add to the same
// arrays.
//
// The result has the key as first column and then one column per function. It holds only the groups that meet all
// conditions.
//
// Evidence: research/experiments/081-*, research/experiments/118-*, research/experiments/122-*. The names of the
// overriding functions are dictated by DuckDB.
class PhysicalDenseAggregate : public duckdb::PhysicalOperator {
 private:
  DenseGroupKey key_;                              // The key.
  std::vector<DenseAggregateFunction> functions_;  // The functions of the result.
  std::vector<GroupCondition> conditions_;         // The conditions of the groups; none returns every group.

 protected:
  duckdb::SourceResultType GetDataInternal(duckdb::ExecutionContext& context, duckdb::DataChunk& chunk,
                                           duckdb::OperatorSourceInput& input) const override;

 public:
  //______________________________________________________________________________________
  // Construct the aggregation of the rows of `input` with a result of `types` and about `estimated_cardinality` rows.
  // Requires: every element of `conditions` names one of `functions`.
  PhysicalDenseAggregate(duckdb::PhysicalPlan& physical_plan, duckdb::vector<duckdb::LogicalType> types,
                         duckdb::PhysicalOperator& input, DenseGroupKey key,
                         std::vector<DenseAggregateFunction> functions, std::vector<GroupCondition> conditions,
                         duckdb::idx_t estimated_cardinality);

  [[nodiscard]] duckdb::string GetName() const override { return "DENSE_AGGREGATE"; }
  [[nodiscard]] duckdb::InsertionOrderPreservingMap<duckdb::string> ParamsToString() const override;

  // The input.
  [[nodiscard]] bool IsSink() const override { return true; }
  [[nodiscard]] bool ParallelSink() const override { return true; }
  [[nodiscard]] bool SinkOrderDependent() const override { return false; }
  duckdb::unique_ptr<duckdb::GlobalSinkState> GetGlobalSinkState(duckdb::ClientContext& context) const override;
  duckdb::unique_ptr<duckdb::LocalSinkState> GetLocalSinkState(duckdb::ExecutionContext& context) const override;
  duckdb::SinkResultType Sink(duckdb::ExecutionContext& context, duckdb::DataChunk& chunk,
                              duckdb::OperatorSinkInput& input) const override;

  // The result.
  [[nodiscard]] bool IsSource() const override { return true; }
  [[nodiscard]] bool ParallelSource() const override { return true; }
  [[nodiscard]] duckdb::OrderPreservationType SourceOrder() const override {
    return duckdb::OrderPreservationType::NO_ORDER;
  }
  duckdb::unique_ptr<duckdb::GlobalSourceState> GetGlobalSourceState(duckdb::ClientContext& context) const override;
  duckdb::unique_ptr<duckdb::LocalSourceState> GetLocalSourceState(
      duckdb::ExecutionContext& context, duckdb::GlobalSourceState& global_state) const override;
};

}  // namespace dse

#endif  // DSE_PHYSICAL_DENSE_AGGREGATE_H
