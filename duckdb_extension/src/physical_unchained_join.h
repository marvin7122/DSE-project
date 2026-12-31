#ifndef DSE_PHYSICAL_UNCHAINED_JOIN_H
#define DSE_PHYSICAL_UNCHAINED_JOIN_H

#include <cstdint>     // std::uint64_t
#include <functional>  // std::reference_wrapper
#include <optional>    // std::optional
#include <vector>      // std::vector

#include "duckdb.hpp"
#include "duckdb/execution/operator/join/physical_comparison_join.hpp"  // duckdb::PhysicalComparisonJoin
#include "key_packing.h"                                                // dse::KeyColumn
#include "packed_values.h"                                              // dse::PackedLayout, dse::ValueRange
#include "row_numbers.h"                                                // dse::RowNumberPlace

namespace dse {

// Represents the two inputs of a join.
struct JoinSides {
  std::reference_wrapper<duckdb::PhysicalOperator> probe_side;  // The operator whose rows look for matches.
  std::reference_wrapper<duckdb::PhysicalOperator> build_side;  // The operator whose rows go into the table.
};

// Represents which columns of its two inputs a join reads.
struct JoinColumns {
  std::vector<KeyColumn> key_columns{};                  // The keys, at least one.
  duckdb::vector<duckdb::idx_t> probe_output_columns{};  // The probe columns of the result, which come first.
  duckdb::vector<duckdb::idx_t> build_output_columns{};  // The build columns of the result.
};

// Represents a build key in the result. It equals the probe key of the match, so the result takes it from there.
struct KeyOutputColumn {
  duckdb::idx_t probe_column{};   // The key column in the chunks of the probe side.
  duckdb::idx_t output_column{};  // The column of the result.
};

// Represents a build column whose values the build tuples hold.
struct ValueColumn {
  duckdb::idx_t input_column{};   // The column in the chunks of the build side.
  duckdb::idx_t output_column{};  // The column of the result.
};

// Represents where the build columns of the result come from.
struct BuildOutput {
  duckdb::vector<KeyOutputColumn> key_columns{};       // The columns of the result that hold a build key.
  duckdb::vector<ValueColumn> value_columns{};         // Element `v` = the column of value `v` of the build tuples.
  duckdb::vector<duckdb::idx_t> row_input_columns{};   // The columns of the build side that the rows store.
  duckdb::vector<duckdb::idx_t> row_output_columns{};  // `row_output_columns[c]` = where column `c` of the rows goes.
  duckdb::vector<duckdb::LogicalType> row_types{};     // The types of the columns of the rows.
  // Holds the places of the value columns if they share the payload of a `NarrowTuple`: column `c` of the layout is
  // element `c` of `value_columns`. Empty if every value has 8 bytes of its own.
  std::optional<PackedLayout> packed_layout{};
  // Set if the payload holds the packed values below the number of a stored row: then both `value_columns` and
  // `row_types` have elements, and `packed_layout` is set.
  std::optional<RowNumberPlace> row_number_place{};
};

// Represents what the planner knows about the rows of the build side.
struct BuildStatistics {
  // `ranges[i]` = the values of column `i`, or nothing if they are not known; the columns behind the end of the list
  // are not known either.
  std::vector<std::optional<ValueRange>> ranges{};
  std::optional<std::uint64_t> row_bound{};  // The build side cannot have more rows, if a bound is known.
};

//______________________________________________________________________________________________________________________
// Represents the inner or semi join of two DuckDB operators on integer keys with the tables of this project. Several
// key columns are packed into one `JoinKey`. Evidence: research/experiments/076-*.
//
// The build side is a sink: every thread collects one build tuple per row. `Finalize` builds the table over all build
// tuples. The probe side is a streaming operator: it probes the table with one chunk at a time. Rows with a NULL key
// are dropped on both sides, because NULL is not equal to any key.
//
// The rows do not contain the build key: it equals the probe key of a match, so the output takes the key from the probe
// side. Evidence: research/experiments/066-*. If the output has at most three other build columns, and each fits into
// 64 bits, the build tuple holds their values, as in the paper. Evidence: research/experiments/064-* and 070-*.
// If two or three integer columns fit into 64 bits together by their ranges, they share the payload of a tuple of 16
// bytes (`PackedLayout`). Evidence: research/experiments/096-*.
// Otherwise, every thread stores the columns in DuckDB's row format, and the build tuple holds the address of the row.
// An inner join with a large build side can keep its integer columns packed in the tuple and store only the other ones:
// then the payload holds the values and the number of the row. Evidence: research/experiments/125-*.
//
// `Tuple` is `NarrowTuple` or `WideTuple`; `plan_unchained_join` chooses the smaller one that is sufficient.
//
// The names of the overriding functions are dictated by DuckDB.
template <typename Tuple>
class PhysicalUnchainedJoin : public duckdb::PhysicalComparisonJoin {
 private:
  JoinColumns join_columns_;  // The columns that the join reads.
  BuildOutput build_output_;  // Where the build columns of the result come from; all value columns fit into a tuple.

 protected:
  duckdb::OperatorResultType ExecuteInternal(duckdb::ExecutionContext& context, duckdb::DataChunk& input,
                                             duckdb::DataChunk& chunk, duckdb::GlobalOperatorState& global_state,
                                             duckdb::OperatorState& state) const override;

 public:
  //______________________________________________________________________________________
  // Construct the join of `sides` of the type `join_type`, inner or semi, that computes `logical_join` with its
  // `conditions`, one per key column. `scan_filters` names the scans that can use filters; DuckDB passes null if there
  // is none.
  PhysicalUnchainedJoin(duckdb::PhysicalPlan& physical_plan, duckdb::LogicalOperator& logical_join,
                        duckdb::JoinType join_type, JoinSides sides, JoinColumns join_columns, BuildOutput build_output,
                        duckdb::vector<duckdb::JoinCondition> conditions,
                        duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters);

  [[nodiscard]] duckdb::string GetName() const override { return "UNCHAINED_JOIN"; }
  // Add to the plan how many bits of values are beside the number of a stored row.
  [[nodiscard]] duckdb::InsertionOrderPreservingMap<duckdb::string> ParamsToString() const override;

  // The probe side.
  duckdb::unique_ptr<duckdb::OperatorState> GetOperatorState(duckdb::ExecutionContext& context) const override;
  [[nodiscard]] bool ParallelOperator() const override { return true; }

  // The build side.
  [[nodiscard]] bool IsSink() const override { return true; }
  [[nodiscard]] bool ParallelSink() const override { return true; }
  duckdb::unique_ptr<duckdb::GlobalSinkState> GetGlobalSinkState(duckdb::ClientContext& context) const override;
  duckdb::unique_ptr<duckdb::LocalSinkState> GetLocalSinkState(duckdb::ExecutionContext& context) const override;
  duckdb::SinkResultType Sink(duckdb::ExecutionContext& context, duckdb::DataChunk& chunk,
                              duckdb::OperatorSinkInput& input) const override;
  duckdb::SinkCombineResultType Combine(duckdb::ExecutionContext& context,
                                        duckdb::OperatorSinkCombineInput& input) const override;
  duckdb::SinkFinalizeType Finalize(duckdb::Pipeline& pipeline, duckdb::Event& event, duckdb::ClientContext& context,
                                    duckdb::OperatorSinkFinalizeInput& input) const override;
};

//______________________________________________________________________________________________________________________
// Return a new operator of `planner` that joins `sides` with the type `join_type`, inner or semi, and computes
// `logical_join` with its `conditions`, one per key column. `scan_filters` names the scans that can use filters; DuckDB
// passes null if there is none. `build_statistics` describes the rows of the build side.
[[nodiscard]] duckdb::PhysicalOperator& plan_unchained_join(
    duckdb::PhysicalPlanGenerator& planner, duckdb::LogicalOperator& logical_join, duckdb::JoinType join_type,
    JoinSides sides, JoinColumns join_columns, duckdb::vector<duckdb::JoinCondition> conditions,
    duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters, const BuildStatistics& build_statistics);

}  // namespace dse

#endif  // DSE_PHYSICAL_UNCHAINED_JOIN_H
