#ifndef DSE_TUPLE_VALUES_H
#define DSE_TUPLE_VALUES_H

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <span>     // std::span
#include <vector>   // std::vector

#include "duckdb.hpp"
#include "key_types.h"    // dse::JoinKey, dse::RowTuple
#include "worker_team.h"  // dse::WorkerTeam

namespace dse {

// Represents the place of a build tuple in a list of blocks.
struct TuplePosition {
  std::size_t block_index{};  // The block in the list.
  std::size_t tuple_index{};  // The tuple in the block.
};

// Represents a value of a column that contains NULL.
struct NullableValue {
  std::uint64_t bits{};  // The value as in the payload of a build tuple; without meaning for NULL.
  bool is_null{false};   // Whether the value is NULL.
};

// Represents what the payloads of a table over the values of a column are.
enum class ValuePayload : std::uint8_t {
  kValue,                 // The payload is the value itself; the column has no NULL.
  kNullableValueAddress,  // The payload is the address of a `NullableValue`.
};

//______________________________________________________________________________________________________________________
// Return whether a value of the physical type `type` fits into the 64 bits of a payload.
[[nodiscard]] bool fits_into_payload(duckdb::PhysicalType type);

//______________________________________________________________________________________________________________________
// Append one tuple per element of `keys` to the last block of `tuple_blocks`: tuple `i` gets the key `keys[i]` and, as
// the payload, the value of `column` in row `rows[i]`. Append the positions of the tuples whose value is NULL to
// `null_positions`. Requires: `tuple_blocks` is not empty, and `fits_into_payload` holds for the type of `column`.
void append_value_tuples(const duckdb::Vector& column, const duckdb::SelectionVector& rows,
                         std::span<const JoinKey> keys, std::vector<std::vector<RowTuple>>& tuple_blocks,
                         std::vector<TuplePosition>& null_positions);

//______________________________________________________________________________________________________________________
// Move the values of all `tuple_blocks` into the returned lists, one per block, and replace every payload by the
// address of its value. The tuples at `null_positions` get NULL. The workers of `team` share the blocks.
[[nodiscard]] std::vector<std::vector<NullableValue>> move_values_out_of_tuples(
    std::vector<std::vector<RowTuple>>& tuple_blocks, std::span<const TuplePosition> null_positions, WorkerTeam& team);

//______________________________________________________________________________________________________________________
// Write the values of `payloads` to the first rows of `result`, a flat vector, and set its size.
// Requires: `fits_into_payload` holds for the type of `result`, and `payloads` has at most `STANDARD_VECTOR_SIZE`
// elements.
void write_values(std::span<const std::uint64_t> payloads, ValuePayload payload_kind, duckdb::Vector& result);

}  // namespace dse

#endif  // DSE_TUPLE_VALUES_H
