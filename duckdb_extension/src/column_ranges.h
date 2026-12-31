#ifndef DSE_COLUMN_RANGES_H
#define DSE_COLUMN_RANGES_H

#include <cstdint>   // std::uint8_t
#include <optional>  // std::optional
#include <vector>    // std::vector

#include "duckdb.hpp"
#include "packed_values.h"  // dse::ValueRange

namespace dse {

// What the ranges of the columns of a query can come from.
enum class RangeSource : std::uint8_t {
  kTablesAndTypes,  // The statistics of the tables, and the types. The query changes no table.
  // As `kTablesAndTypes`, but the query changes a table outside of its common table expressions. Its rows can grow
  // while it runs, so no number of rows is a bound (E125).
  kWritingQuery,
  kTypes,  // The types only, because the query changes tables, so that their statistics can be outdated.
};

//______________________________________________________________________________________________________________________
// Return `kTypes` if a common table expression of `plan` inserts, updates or deletes rows: the rest of the query can
// read these rows, but the statistics at planning time do not describe them. DuckDB then does not use statistics either
// (`CTEContainsDML` in its optimizer).
[[nodiscard]] RangeSource choose_range_source(const duckdb::LogicalOperator& plan);

//______________________________________________________________________________________________________________________
// Return the values that the columns of `build_side` can have, element `i` for column `i`, for the integer and `BOOL`
// columns, and nothing for the others. With `kTablesAndTypes` a range comes from the statistics of the table column
// that the column passes on, possibly through casts between integer types, and else from the type. The statistics are
// the ones of the tables that the query of `context` sees; they can be wrong for other sources, so the reader of a
// value has to check the range.
[[nodiscard]] std::vector<std::optional<ValueRange>> find_build_ranges(duckdb::ClientContext& context,
                                                                       duckdb::LogicalOperator& build_side,
                                                                       RangeSource source);

//______________________________________________________________________________________________________________________
// Return a number of rows that the result of `plan` cannot exceed, or nothing if none is known: the `max_cardinality`
// of a table scan, passed through filters and projections, which add no row. A query that changes a table has none
// (`kWritingQuery`, `kTypes`). Evidence: research/experiments/125-integers-beside-text/.
[[nodiscard]] std::optional<std::uint64_t> find_row_bound(duckdb::ClientContext& context, duckdb::LogicalOperator& plan,
                                                          RangeSource source);

}  // namespace dse

#endif  // DSE_COLUMN_RANGES_H
