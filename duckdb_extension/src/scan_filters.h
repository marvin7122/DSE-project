#ifndef DSE_SCAN_FILTERS_H
#define DSE_SCAN_FILTERS_H

#include <span>    // std::span
#include <vector>  // std::vector

#include "duckdb.hpp"
#include "duckdb/execution/operator/join/join_filter_pushdown.hpp"      // duckdb::JoinFilterGlobalState
#include "duckdb/execution/operator/join/physical_comparison_join.hpp"  // duckdb::PhysicalComparisonJoin
#include "duckdb/planner/filter/table_filter_functions.hpp"             // duckdb::PrefixRangeFilter
#include "key_packing.h"                                                // dse::KeyPart
#include "key_types.h"                                                  // dse::NarrowTuple, dse::WideTuple
#include "worker_team.h"                                                // dse::WorkerTeam

namespace dse {

// Represents the finished build side of a join, from which the filters are made.
template <typename Tuple>
struct BuildKeys {
  std::span<const std::span<const Tuple>> tuple_ranges{};  // The build tuples; none has a NULL key.
  std::size_t tuple_count{};                               // The number of tuples in all ranges.
  // `key_parts[c]` = the place of the key column of condition `c` in the keys of the tuples. The conditions that
  // follow have no column in the keys. If there are several key columns, their conditions compare with `=`.
  std::span<const KeyPart> key_parts{};
};

//______________________________________________________________________________________________________________________
// Send filters for the keys of `build_keys` to the scans of the probe side of `join`, so that the scans drop rows
// without a match: the range of every key column and, where DuckDB's hash join would send one for a single column, a
// bitmap of its range or a Bloom filter. A row that passes these filters can still be without a match, because the
// filters of several key columns do not say which values belong together. A join with several key columns gets no
// bitmap or Bloom filter for a column whose build values are so many of its range that DuckDB's scan would turn the
// filter off. The workers of `team` fill the bitmaps and the Bloom filters.
//
// Return the bitmaps that were made. The scans refer to them, so the caller must keep them until the query ends.
// Requires: `join` has a `filter_pushdown` and returns no probe row without a match, `filter_state` holds the smallest
// and the largest key of all build threads, and there is at least one build tuple.
template <typename Tuple>
std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> push_scan_filters(
    duckdb::ClientContext& context, const duckdb::PhysicalComparisonJoin& join,
    duckdb::JoinFilterGlobalState& filter_state, BuildKeys<Tuple> build_keys, WorkerTeam& team);

}  // namespace dse

#endif  // DSE_SCAN_FILTERS_H
