#ifndef DSE_ROW_STORAGE_H
#define DSE_ROW_STORAGE_H

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <span>     // std::span

#include "duckdb.hpp"
#include "duckdb/common/types/row/tuple_data_collection.hpp"  // duckdb::TupleDataCollection

namespace dse {

//______________________________________________________________________________________________________________________
// Return the row layout for columns of the types `column_types`.
// Requires: there is at least one column, because DuckDB divides by the size of a row.
[[nodiscard]] duckdb::shared_ptr<duckdb::TupleDataLayout> make_row_layout(
    const duckdb::vector<duckdb::LogicalType>& column_types);

// Represents the rows that one thread has stored.
struct RowsOfThread {
  duckdb::TupleDataCollection rows;             // The rows of this thread.
  duckdb::TupleDataAppendState append_state{};  // The place in `rows` where the next rows go.
  duckdb::DataChunk row_columns{};              // The columns of the current chunk that the rows store.

  //______________________________________________________________________________________
  // Construct an empty collection of rows with columns of the types `row_types`.
  RowsOfThread(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& row_types);

  //______________________________________________________________________________________
  // Store the columns `input_columns` of the first `row_count` rows that `selected_rows` names in `chunk`. Return the
  // addresses of the stored rows, which the next call overwrites.
  std::span<const duckdb::data_ptr_t> append(duckdb::DataChunk& chunk,
                                             const duckdb::vector<duckdb::idx_t>& input_columns,
                                             const duckdb::SelectionVector& selected_rows, std::size_t row_count);
};

//______________________________________________________________________________________________________________________
// Write the stored `rows` at `addresses` to the first rows of `result`: column `c` of the rows goes to column
// `output_columns[c]`. An address is the bits of a `duckdb::data_ptr_t`, as a payload holds them. `address_vector` is
// memory for the call. Requires: there are at most `STANDARD_VECTOR_SIZE` addresses, and the rows are pinned.
void gather_rows(const duckdb::TupleDataCollection& rows, std::span<const std::uint64_t> addresses,
                 const duckdb::vector<duckdb::idx_t>& output_columns, duckdb::Vector& address_vector,
                 duckdb::DataChunk& result);

}  // namespace dse

#endif  // DSE_ROW_STORAGE_H
