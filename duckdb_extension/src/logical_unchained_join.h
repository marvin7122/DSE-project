#ifndef DSE_LOGICAL_UNCHAINED_JOIN_H
#define DSE_LOGICAL_UNCHAINED_JOIN_H

#include <cstdint>   // std::uint64_t
#include <optional>  // std::optional
#include <vector>    // std::vector

#include "column_ranges.h"  // dse::RangeSource
#include "duckdb.hpp"
#include "duckdb/planner/operator/logical_comparison_join.hpp"     // duckdb::LogicalComparisonJoin
#include "duckdb/planner/operator/logical_extension_operator.hpp"  // duckdb::LogicalExtensionOperator
#include "key_packing.h"                                           // dse::KeyPart
#include "packed_values.h"                                         // dse::ValueRange

namespace dse {

//______________________________________________________________________________________________________________________
// Return whether the unchained join can compute `join`: an inner or semi join whose conditions all compare two columns
// of the same integer type with `=`. The values of several key columns must fit into 64 bits together.
[[nodiscard]] bool can_use_unchained_join(const duckdb::LogicalComparisonJoin& join);

//______________________________________________________________________________________________________________________
// Represents an inner or semi join on integer keys in the logical plan, which the unchained hash table computes. The
// first child is the probe side and the second child is the build side, as in `LogicalComparisonJoin`. The result has
// the same columns as the replaced join.
//
// The names of the overriding functions are dictated by DuckDB.
class LogicalUnchainedJoin : public duckdb::LogicalExtensionOperator {
 private:
  // `expressions[2 * c]` and `expressions[2 * c + 1]` of the base class = key column `c` of the probe side and of the
  // build side.
  duckdb::JoinType join_type_;  // `INNER`, or `SEMI`, whose result has only the columns of the probe side.
  duckdb::vector<duckdb::ProjectionIndex> probe_projection_{};  // The probe columns of the result; empty means all.
  duckdb::vector<duckdb::ProjectionIndex> build_projection_{};  // The build columns of the result; empty means all.
  duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters_{};  // The scans that can use filters; can be null.
  std::vector<KeyPart> key_parts_{};  // `key_parts_[c]` = the place of key column `c` in the packed key.
  // `build_ranges_[i]` = the values of column `i` of the build side, or nothing if they are not known.
  std::vector<std::optional<ValueRange>> build_ranges_{};
  std::optional<std::uint64_t> build_row_bound_{};  // The build side has at most this many rows, if that is known.

 protected:
  void ResolveTypes() override;

 public:
  //______________________________________________________________________________________
  // Construct the operator from `join` and take over its children and its key columns. `context` is the one of the
  // query, and `range_source` says whether its statistics give the values of the build columns.
  // Requires: `can_use_unchained_join(join)`.
  LogicalUnchainedJoin(duckdb::ClientContext& context, duckdb::LogicalComparisonJoin& join, RangeSource range_source);

  duckdb::vector<duckdb::ColumnBinding> GetColumnBindings() override;
  void ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                             duckdb::vector<duckdb::ColumnBinding>& bindings) override;
  duckdb::PhysicalOperator& CreatePlan(duckdb::ClientContext& context, duckdb::PhysicalPlanGenerator& planner) override;
  [[nodiscard]] duckdb::string GetName() const override { return "UNCHAINED_JOIN"; }
  [[nodiscard]] duckdb::string GetExtensionName() const override { return "unchained"; }
};

}  // namespace dse

#endif  // DSE_LOGICAL_UNCHAINED_JOIN_H
