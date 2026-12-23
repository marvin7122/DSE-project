#ifndef DSE_LOGICAL_UNCHAINED_JOIN_H
#define DSE_LOGICAL_UNCHAINED_JOIN_H

#include "duckdb.hpp"
#include "duckdb/planner/operator/logical_comparison_join.hpp"     // duckdb::LogicalComparisonJoin
#include "duckdb/planner/operator/logical_extension_operator.hpp"  // duckdb::LogicalExtensionOperator

namespace dse {

//______________________________________________________________________________________________________________________
// Return whether the unchained join can compute `join`: an inner join with one equality between two columns of the same
// integer type with at most 64 bits.
[[nodiscard]] bool can_use_unchained_join(const duckdb::LogicalComparisonJoin& join);

//______________________________________________________________________________________________________________________
// Represents an inner join on one integer key in the logical plan, which the unchained hash table computes. The first
// child is the probe side and the second child is the build side, as in `LogicalComparisonJoin`. The result has the
// same columns as the replaced join.
//
// The names of the overriding functions are dictated by DuckDB.
class LogicalUnchainedJoin : public duckdb::LogicalExtensionOperator {
 private:
  // `expressions[0]` and `expressions[1]` of the base class = the key columns of the probe side and the build side.
  duckdb::vector<duckdb::ProjectionIndex> probe_projection_{};  // The probe columns of the result; empty means all.
  duckdb::vector<duckdb::ProjectionIndex> build_projection_{};  // The build columns of the result; empty means all.
  duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters_{};  // The scans that can use filters; can be null.

 protected:
  void ResolveTypes() override;

 public:
  //______________________________________________________________________________________
  // Construct the operator from `join` and take over its children and its key columns.
  // Requires: `can_use_unchained_join(join)`.
  explicit LogicalUnchainedJoin(duckdb::LogicalComparisonJoin& join);

  duckdb::vector<duckdb::ColumnBinding> GetColumnBindings() override;
  void ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                             duckdb::vector<duckdb::ColumnBinding>& bindings) override;
  duckdb::PhysicalOperator& CreatePlan(duckdb::ClientContext& context, duckdb::PhysicalPlanGenerator& planner) override;
  [[nodiscard]] duckdb::string GetName() const override { return "UNCHAINED_JOIN"; }
  [[nodiscard]] duckdb::string GetExtensionName() const override { return "unchained"; }
};

}  // namespace dse

#endif  // DSE_LOGICAL_UNCHAINED_JOIN_H
