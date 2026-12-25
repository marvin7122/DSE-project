#ifndef DSE_LOGICAL_RIGHT_JOIN_H
#define DSE_LOGICAL_RIGHT_JOIN_H

#include <optional>  // std::optional

#include "duckdb.hpp"
#include "duckdb/planner/operator/logical_comparison_join.hpp"     // duckdb::LogicalComparisonJoin
#include "duckdb/planner/operator/logical_extension_operator.hpp"  // duckdb::LogicalExtensionOperator
#include "physical_right_join.h"                                   // dse::NullComparison, dse::NullKeys

namespace dse {

//______________________________________________________________________________________________________________________
// Return whether `PhysicalRightJoin` can compute `join`: a semi or anti join that returns rows of the build side. Its
// condition on the keys compares two columns of the same integer type with `=` or
// `IS NOT DISTINCT FROM`. It has at most one more condition, `<>` or `IS DISTINCT FROM` between two integer columns.
[[nodiscard]] bool can_use_right_join(duckdb::LogicalComparisonJoin& join);

//______________________________________________________________________________________________________________________
// Represents a semi or anti join in the logical plan that returns rows of the build side. The first child is the probe
// side and the second child is the build side, as in `LogicalComparisonJoin`. The result has the same columns as the
// replaced join.
//
// The names of the overriding functions are dictated by DuckDB.
class LogicalRightJoin : public duckdb::LogicalExtensionOperator {
 private:
  // `expressions[2 * c]` and `expressions[2 * c + 1]` of the base class = the columns of the probe side and of the
  // build side in condition `c`: first the keys, then the values that must differ, if there is this condition.
  duckdb::JoinType join_type_;                                         // `RIGHT_SEMI` or `RIGHT_ANTI`.
  NullKeys null_keys_{NullKeys::kNeverMatch};                          // What the first condition does with NULL.
  std::optional<NullComparison> difference_{};                         // The second condition, if there is one.
  duckdb::vector<duckdb::ProjectionIndex> build_projection_{};         // The columns of the result; empty means all.
  duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters_{};  // The scans that can use filters; can be null.

 protected:
  void ResolveTypes() override;

 public:
  //______________________________________________________________________________________
  // Construct the operator from `join` and take over its children and the columns of its conditions.
  // Requires: `can_use_right_join(join)`.
  explicit LogicalRightJoin(duckdb::LogicalComparisonJoin& join);

  duckdb::vector<duckdb::ColumnBinding> GetColumnBindings() override;
  void ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                             duckdb::vector<duckdb::ColumnBinding>& bindings) override;
  duckdb::PhysicalOperator& CreatePlan(duckdb::ClientContext& context, duckdb::PhysicalPlanGenerator& planner) override;
  [[nodiscard]] duckdb::string GetName() const override { return "UNCHAINED_JOIN"; }
  [[nodiscard]] duckdb::string GetExtensionName() const override { return "unchained"; }
};

}  // namespace dse

#endif  // DSE_LOGICAL_RIGHT_JOIN_H
