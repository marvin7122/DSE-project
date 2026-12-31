#ifndef DSE_LOGICAL_DENSE_AGGREGATE_H
#define DSE_LOGICAL_DENSE_AGGREGATE_H

#include <vector>  // std::vector

#include "duckdb.hpp"
#include "duckdb/planner/operator/logical_aggregate.hpp"           // duckdb::LogicalAggregate
#include "duckdb/planner/operator/logical_extension_operator.hpp"  // duckdb::LogicalExtensionOperator
#include "physical_dense_aggregate.h"                              // dse::DenseAggregateFunction, dse::DenseGroupKey

namespace dse {

//______________________________________________________________________________________________________________________
// Return whether `PhysicalDenseAggregate` can and should compute `aggregate`: it has one integer key, whose range in
// DuckDB's statistics is not much larger than the estimated number of input rows, and only the functions `sum` over
// integers or decimals and `count`, without `DISTINCT`, `FILTER` and `ORDER BY`.
[[nodiscard]] bool can_use_dense_aggregate(const duckdb::LogicalAggregate& aggregate);

//______________________________________________________________________________________________________________________
// Represents a `GROUP BY` on one dense key in the logical plan. The result has the same columns as the replaced
// operator.
//
// The names of the overriding functions are dictated by DuckDB.
class LogicalDenseAggregate : public duckdb::LogicalExtensionOperator {
 private:
  // `expressions[c]` of the base class = column `c` of the input of the physical operator: first the key, then the
  // arguments of the functions.
  duckdb::TableIndex group_index_;                      // The table index of the key in the result.
  duckdb::TableIndex aggregate_index_;                  // The table index of the functions in the result.
  DenseGroupKey key_;                                   // The key.
  std::vector<DenseAggregateFunction> functions_{};     // The functions.
  duckdb::vector<duckdb::LogicalType> result_types_{};  // The types of the key and of the functions.
  std::vector<GroupCondition> conditions_{};            // The conditions of the groups of the result.

 protected:
  void ResolveTypes() override { types = result_types_; }

 public:
  //______________________________________________________________________________________
  // Construct the operator from `aggregate` and take over its child and its expressions. The result holds only the
  // groups that meet all `conditions`.
  // Requires: `can_use_dense_aggregate(aggregate)`, and every element of `conditions` names a function of `aggregate`.
  LogicalDenseAggregate(duckdb::LogicalAggregate& aggregate, std::vector<GroupCondition> conditions);

  duckdb::vector<duckdb::ColumnBinding> GetColumnBindings() override;
  [[nodiscard]] duckdb::vector<duckdb::TableIndex> GetTableIndex() const override {
    return {group_index_, aggregate_index_};
  }
  void ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                             duckdb::vector<duckdb::ColumnBinding>& bindings) override;
  duckdb::PhysicalOperator& CreatePlan(duckdb::ClientContext& context, duckdb::PhysicalPlanGenerator& planner) override;
  [[nodiscard]] duckdb::string GetName() const override { return "DENSE_AGGREGATE"; }
  [[nodiscard]] duckdb::string GetExtensionName() const override { return "unchained"; }
};

}  // namespace dse

#endif  // DSE_LOGICAL_DENSE_AGGREGATE_H
