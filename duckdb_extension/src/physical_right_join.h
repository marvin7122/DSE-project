#ifndef DSE_PHYSICAL_RIGHT_JOIN_H
#define DSE_PHYSICAL_RIGHT_JOIN_H

#include <cstddef>   // std::size_t
#include <cstdint>   // std::uint8_t
#include <optional>  // std::optional
#include <variant>   // std::holds_alternative, std::variant

#include "duckdb.hpp"
#include "duckdb/execution/operator/join/physical_comparison_join.hpp"  // duckdb::PhysicalComparisonJoin
#include "physical_unchained_join.h"                                    // dse::JoinSides

namespace dse {

// Represents what a condition that asks for different values does with NULL.
enum class NullComparison : std::uint8_t {
  kNeverMatches,  // `<>`: a NULL on either side means that the condition is not true.
  kIsValue,       // `IS DISTINCT FROM`: NULL is different from every other value and not different from NULL.
};

// Represents what the condition on the keys does with NULL.
enum class NullKeys : std::uint8_t {
  kNeverMatch,      // `=`: a row whose key is NULL has no match.
  kMatchEachOther,  // `IS NOT DISTINCT FROM`: two rows whose keys are NULL have equal keys.
};

// Represents the condition that two columns have different values.
struct DifferentValues {
  duckdb::idx_t probe_column{};  // The column in the chunks of the probe side.
  duckdb::idx_t build_column{};  // The other column in the chunks of the build side.
  std::size_t value_index{};     // The value of the build tuples that holds this other column.
  NullComparison null_comparison{NullComparison::kNeverMatches};  // What the condition does with NULL.
};

// Represents that the first values of the build tuples are the columns of the result, in this order.
struct OutputFromValues {
  std::size_t column_count{};  // The number of columns of the result.
};

// Represents that the columns of the result are kept in rows, whose address is value 0 of the build tuples.
struct OutputFromRows {
  duckdb::vector<duckdb::idx_t> build_columns{};  // The columns in the chunks of the build side; at least one.
};

// Represents which columns of its two inputs a right join reads.
struct RightJoinColumns {
  duckdb::idx_t probe_key_column{};                         // The key in the chunks of the probe side.
  duckdb::idx_t build_key_column{};                         // The key in the chunks of the build side.
  NullKeys null_keys{NullKeys::kNeverMatch};                // What the condition on the keys does with NULL.
  std::optional<DifferentValues> difference{};              // The second condition, if there is one.
  std::variant<OutputFromValues, OutputFromRows> output{};  // Where the columns of the result are.
  // The columns in the chunks of the build side that the last values of the build tuples hold. They are the first
  // values too, unless value 0 is the address of a row. Each column fits into a value, and there are at most three
  // values.
  duckdb::vector<duckdb::idx_t> value_columns{};

  //______________________________________________________________________________________
  // Return the index of the value that holds the first of the `value_columns`.
  [[nodiscard]] std::size_t get_first_value_index() const {
    return std::holds_alternative<OutputFromRows>(output) ? 1 : 0;
  }
};

//______________________________________________________________________________________________________________________
// Represents a semi or anti join of two DuckDB operators that returns rows of the build side: the ones with a match
// (`RIGHT_SEMI`) or without one (`RIGHT_ANTI`), each once.
//
// The build side is a sink: every thread collects the needed columns of its rows. `Finalize` builds a table from the
// key to the positions of the rows. The probe side marks the rows that it matches and returns nothing. When it has
// finished, the operator is the source of a second pipeline, which returns the rows with or without a mark.
//
// Evidence: research/experiments/078-*. The names of the overriding functions are dictated by DuckDB.
class PhysicalRightJoin : public duckdb::PhysicalComparisonJoin {
 private:
  RightJoinColumns join_columns_;  // The columns that the join reads.

 protected:
  duckdb::OperatorResultType ExecuteInternal(duckdb::ExecutionContext& context, duckdb::DataChunk& input,
                                             duckdb::DataChunk& chunk, duckdb::GlobalOperatorState& global_state,
                                             duckdb::OperatorState& state) const override;
  duckdb::SourceResultType GetDataInternal(duckdb::ExecutionContext& context, duckdb::DataChunk& chunk,
                                           duckdb::OperatorSourceInput& input) const override;

 public:
  //______________________________________________________________________________________
  // Construct the join of `sides` of the type `join_type`, `RIGHT_SEMI` or `RIGHT_ANTI`, that computes `logical_join`.
  // `conditions[0]` compares the keys. `scan_filters` names the scans that can use filters; DuckDB passes null if there
  // is none, and always for `RIGHT_ANTI`, whose result needs all probe rows only to mark matches.
  PhysicalRightJoin(duckdb::PhysicalPlan& physical_plan, duckdb::LogicalOperator& logical_join,
                    duckdb::JoinType join_type, JoinSides sides, RightJoinColumns join_columns,
                    duckdb::vector<duckdb::JoinCondition> conditions,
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

#endif  // DSE_PHYSICAL_RIGHT_JOIN_H
