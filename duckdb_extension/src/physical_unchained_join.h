#ifndef DSE_PHYSICAL_UNCHAINED_JOIN_H
#define DSE_PHYSICAL_UNCHAINED_JOIN_H

#include <functional>  // std::reference_wrapper
#include <optional>    // std::optional

#include "duckdb.hpp"
#include "duckdb/execution/operator/join/physical_comparison_join.hpp"  // duckdb::PhysicalComparisonJoin

namespace dse {

// Represents the two inputs of a join.
struct JoinSides {
  std::reference_wrapper<duckdb::PhysicalOperator> probe_side;  // The operator whose rows look for matches.
  std::reference_wrapper<duckdb::PhysicalOperator> build_side;  // The operator whose rows go into the table.
};

// Represents which columns of its two inputs a join reads.
struct JoinColumns {
  duckdb::idx_t probe_key_column{};                      // The key in the chunks of the probe side.
  duckdb::idx_t build_key_column{};                      // The key in the chunks of the build side.
  duckdb::vector<duckdb::idx_t> probe_output_columns{};  // The probe columns of the result, which come first.
  duckdb::vector<duckdb::idx_t> build_output_columns{};  // The build columns of the result.
};

// Represents the build column whose values are the payloads of the table.
struct ValueColumn {
  duckdb::idx_t input_column{};   // The column in the chunks of the build side.
  duckdb::idx_t output_column{};  // The column of the result.
};

//______________________________________________________________________________________________________________________
// Represents the inner join of two DuckDB operators on one integer key with `dse::UnchainedHashTable`.
//
// The build side is a sink: every thread stores the output columns in DuckDB's row format and collects one build tuple
// per row, with the key and the address of the row. `Finalize` builds the table over all build tuples. The probe side
// is a streaming operator: it probes the table with one chunk at a time and reads the build columns through the row
// addresses. Rows with a NULL key are dropped on both sides, because NULL is not equal to any key.
//
// The rows do not contain the build key: it equals the probe key of a match, so the output takes the key from the probe
// side. If the output has no other build column, the join stores no rows. Evidence: research/experiments/066-*.
// If it has one that fits into 64 bits, the join stores no rows either: the build tuple holds the value instead of the
// address of a row, as in the paper. Evidence: research/experiments/064-*.
//
// The names of the overriding functions are dictated by DuckDB.
class PhysicalUnchainedJoin : public duckdb::PhysicalComparisonJoin {
 private:
  JoinColumns join_columns_;                            // The columns that the join reads.
  duckdb::vector<duckdb::idx_t> key_output_columns_{};  // The columns of the result that hold the build key.
  std::optional<ValueColumn> value_column_{};  // The column in the tuples; if there is one, the join stores no rows.
  duckdb::vector<duckdb::idx_t> row_input_columns_{};   // The columns of the build side that the rows store.
  duckdb::vector<duckdb::idx_t> row_output_columns_{};  // `row_output_columns_[c]` = where column `c` of the rows goes.
  duckdb::vector<duckdb::LogicalType> row_types_{};     // The types of the columns of the rows.

 protected:
  duckdb::OperatorResultType ExecuteInternal(duckdb::ExecutionContext& context, duckdb::DataChunk& input,
                                             duckdb::DataChunk& chunk, duckdb::GlobalOperatorState& global_state,
                                             duckdb::OperatorState& state) const override;

 public:
  //______________________________________________________________________________________
  // Construct the join of `sides` that computes `logical_join`, whose only condition is `conditions[0]`. `scan_filters`
  // names the scans that can use filters; DuckDB passes null if there is none.
  PhysicalUnchainedJoin(duckdb::PhysicalPlan& physical_plan, duckdb::LogicalOperator& logical_join, JoinSides sides,
                        JoinColumns join_columns, duckdb::vector<duckdb::JoinCondition> conditions,
                        duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters);

  [[nodiscard]] duckdb::string GetName() const override { return "UNCHAINED_JOIN"; }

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

}  // namespace dse

#endif  // DSE_PHYSICAL_UNCHAINED_JOIN_H
