#include "row_storage.h"

#include <algorithm>  // std::ranges::transform
#include <bit>        // std::bit_cast
#include <cassert>    // assert

#include "duckdb/common/enums/memory_tag.hpp"  // duckdb::MemoryTag

namespace dse {

//______________________________________________________________________________________________________________________
duckdb::shared_ptr<duckdb::TupleDataLayout> make_row_layout(const duckdb::vector<duckdb::LogicalType>& column_types) {
  assert(!column_types.empty() && "A row layout needs a column; a join without row columns must not store rows.");
  auto layout = duckdb::make_shared_ptr<duckdb::TupleDataLayout>();
  layout->Initialize(column_types, duckdb::TupleDataValidityType::CAN_HAVE_NULL_VALUES);
  return layout;
}

//______________________________________________________________________________________________________________________
RowsOfThread::RowsOfThread(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& row_types)
    : rows{context, make_row_layout(row_types), duckdb::MemoryTag::HASH_TABLE} {
  // The rows stay pinned, so that their addresses remain valid until the query ends.
  rows.InitializeAppend(append_state, duckdb::TupleDataPinProperties::KEEP_EVERYTHING_PINNED);
  row_columns.InitializeEmpty(row_types);
}

//______________________________________________________________________________________________________________________
std::span<const duckdb::data_ptr_t> RowsOfThread::append(duckdb::DataChunk& chunk,
                                                         const duckdb::vector<duckdb::idx_t>& input_columns,
                                                         const duckdb::SelectionVector& selected_rows,
                                                         std::size_t row_count) {
  assert(row_count <= STANDARD_VECTOR_SIZE && "The rows of one call come from one chunk.");
  row_columns.ReferenceColumns(chunk, input_columns);
  rows.Append(append_state, row_columns, selected_rows, row_count);
  // `Append` leaves the address of every new row in the append state.
  return {duckdb::FlatVector::GetData<duckdb::data_ptr_t>(append_state.chunk_state.row_locations), row_count};
}

//______________________________________________________________________________________________________________________
void gather_rows(const duckdb::TupleDataCollection& rows, std::span<const std::uint64_t> addresses,
                 const duckdb::vector<duckdb::idx_t>& output_columns, duckdb::Vector& address_vector,
                 duckdb::DataChunk& result) {
  assert(addresses.size() <= STANDARD_VECTOR_SIZE && "The rows must fit into one chunk.");
  const std::span<duckdb::data_ptr_t> row_addresses{
      duckdb::FlatVector::GetDataMutable<duckdb::data_ptr_t>(address_vector), addresses.size()};
  std::ranges::transform(addresses, row_addresses.begin(),
                         [](std::uint64_t address) { return std::bit_cast<duckdb::data_ptr_t>(address); });
  const duckdb::SelectionVector& all_rows = *duckdb::FlatVector::IncrementalSelectionVector();
  duckdb::idx_t row_column = 0;
  for (const duckdb::idx_t output_column : output_columns) {
    duckdb::Vector& result_column = result.data[output_column];
    rows.Gather(address_vector, all_rows, addresses.size(), row_column, result_column, all_rows, nullptr);
    duckdb::FlatVector::SetSize(result_column, addresses.size());
    ++row_column;
  }
}

}  // namespace dse
