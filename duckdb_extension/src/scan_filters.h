#ifndef DSE_SCAN_FILTERS_H
#define DSE_SCAN_FILTERS_H

#include <span>    // std::span
#include <vector>  // std::vector

#include "duckdb.hpp"
#include "duckdb/execution/operator/join/join_filter_pushdown.hpp"      // duckdb::JoinFilterGlobalState
#include "duckdb/execution/operator/join/physical_comparison_join.hpp"  // duckdb::PhysicalComparisonJoin
#include "duckdb/planner/filter/table_filter_functions.hpp"             // duckdb::PrefixRangeFilter
#include "key_types.h"                                                  // dse::NarrowTuple, dse::WideTuple
#include "worker_team.h"                                                // dse::WorkerTeam

namespace dse {

// Represents the finished build side of a join, from which the filters are made.
template <typename Tuple>
struct BuildKeys {
  std::span<const std::vector<Tuple>> tuple_blocks{};  // The build tuples; none has a NULL key.
  std::size_t tuple_count{};                           // The number of tuples in all blocks.
};

//______________________________________________________________________________________________________________________
// Send filters for the keys of `build_keys` to the scans of the probe side of `join`, so that the scans drop rows
// without a match: the range of the keys and, where DuckDB's hash join would also send one, a bitmap of the key range
// or a Bloom filter. A join with several key columns sends only their ranges. The workers of `team` fill the bitmap or
// the Bloom filter.
//
// Return the bitmap, or null if none was made. The scans refer to the bitmap, so the caller must keep it until the
// query ends. The type is a nullable pointer because DuckDB hands out the bitmap this way. Requires: `join` has a
// `filter_pushdown`, `filter_state` holds the smallest and the largest key of all build threads, and there is at least
// one build tuple.
template <typename Tuple>
duckdb::unique_ptr<duckdb::PrefixRangeFilter> push_scan_filters(duckdb::ClientContext& context,
                                                                const duckdb::PhysicalComparisonJoin& join,
                                                                duckdb::JoinFilterGlobalState& filter_state,
                                                                BuildKeys<Tuple> build_keys, WorkerTeam& team);

}  // namespace dse

#endif  // DSE_SCAN_FILTERS_H
