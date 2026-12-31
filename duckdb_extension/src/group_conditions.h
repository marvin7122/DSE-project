#ifndef DSE_GROUP_CONDITIONS_H
#define DSE_GROUP_CONDITIONS_H

#include <functional>  // std::reference_wrapper
#include <span>        // std::span
#include <vector>      // std::vector

#include "duckdb.hpp"
#include "duckdb/planner/operator/logical_aggregate.hpp"   // duckdb::LogicalAggregate
#include "duckdb/planner/operator/logical_filter.hpp"      // duckdb::LogicalFilter
#include "duckdb/planner/operator/logical_projection.hpp"  // duckdb::LogicalProjection
#include "physical_dense_aggregate.h"                      // dse::GroupCondition

namespace dse {

//______________________________________________________________________________________________________________________
// Remove from `filter` the conditions, joined by AND, that a dense aggregation can check in place of the filter with
// exactly the same result, and return them. These are the comparisons (`=`, `<>`, `<`, `<=`, `>`, `>=`) of a result of
// `aggregate` with a constant that is not NULL and has the type of that result. All other conditions stay in `filter`.
// Nothing is taken if one of the other conditions is volatile or can throw.
//
// `projections` = the operators between `filter` and `aggregate`, the one below the filter first. A result must pass
// through them unchanged.
//
// Requires: `filter` is above the last of `projections`, or above `aggregate` if there is none.
[[nodiscard]] std::vector<GroupCondition> take_group_conditions(
    duckdb::LogicalFilter& filter, std::span<const std::reference_wrapper<const duckdb::LogicalProjection>> projections,
    const duckdb::LogicalAggregate& aggregate);

}  // namespace dse

#endif  // DSE_GROUP_CONDITIONS_H
