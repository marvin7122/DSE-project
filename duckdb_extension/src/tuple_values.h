#ifndef DSE_TUPLE_VALUES_H
#define DSE_TUPLE_VALUES_H

#include <cstddef>   // std::size_t
#include <cstdint>   // std::uint64_t
#include <expected>  // std::expected
#include <optional>  // std::optional
#include <span>      // std::span
#include <vector>    // std::vector

#include "duckdb.hpp"
#include "join_tuple.h"     // dse::JoinKey, dse::Payload
#include "key_types.h"      // dse::NarrowTuple
#include "packed_values.h"  // dse::NullPresence, dse::PackedColumn
#include "worker_team.h"    // dse::WorkerTeam

namespace dse {

// Represents the place of a build tuple in a list of blocks.
struct TuplePosition {
  std::size_t block_index{};  // The block in the list.
  std::size_t tuple_index{};  // The tuple in the block.
};

//______________________________________________________________________________________________________________________
// Return whether a value of the physical type `type` fits into the 64 bits of a payload.
[[nodiscard]] bool fits_into_payload(duckdb::PhysicalType type);

//______________________________________________________________________________________________________________________
// Write value `value_index` of all `tuples`: tuple `i` gets the value of `column` in row `rows[i]`. Return the indices
// of the tuples whose value is NULL; these tuples get the value 0. Requires: `fits_into_payload` holds for the type of
// `column`, and the tuples have more than `value_index` values.
template <typename Tuple>
[[nodiscard]] std::vector<std::size_t> write_tuple_values(const duckdb::Vector& column,
                                                          const duckdb::SelectionVector& rows, std::size_t value_index,
                                                          std::span<Tuple> tuples);

// Why a column cannot be packed.
struct ValueOutOfRange {};

//______________________________________________________________________________________________________________________
// Add the codes of one column to the payloads of `tuples`: tuple `i` gets the code of `column` in row `rows[i]` at the
// place `place`. Return whether a tuple got NULL, or `ValueOutOfRange` if a value is outside of the range of `place`;
// then the payloads are not usable. Requires: the type of `column` is an integer type or `BOOL`.
[[nodiscard]] std::expected<NullPresence, ValueOutOfRange> write_packed_values(const duckdb::Vector& column,
                                                                               const duckdb::SelectionVector& rows,
                                                                               const PackedColumn& place,
                                                                               std::span<NarrowTuple> tuples);

//______________________________________________________________________________________________________________________
// Write the values that `words` hold at the place `place` to the first rows of `result`, a flat vector, and set its
// size. `nulls` says whether a word can hold NULL in this column. Requires: the type of `result` is an integer type or
// `BOOL`, `words` has at most `STANDARD_VECTOR_SIZE` elements, and none holds NULL if `nulls` is `kNone`.
void read_packed_values(std::span<const std::uint64_t> words, const PackedColumn& place, NullPresence nulls,
                        duckdb::Vector& result);

//______________________________________________________________________________________________________________________
// Replace value `value_index` of the tuples at `null_positions` in `tuple_blocks` by a number that is this value of no
// other tuple, and return this number. The workers of `team` share the search. Requires: `null_positions` is not empty.
template <typename Tuple>
[[nodiscard]] Payload mark_nulls(std::span<const std::span<Tuple>> tuple_blocks,
                                 std::span<const TuplePosition> null_positions, std::size_t value_index,
                                 WorkerTeam& team);

//______________________________________________________________________________________________________________________
// Write the values of `payloads` to the first rows of `result`, a flat vector, and set its size. A payload equal to
// `null_marker` stands for NULL; without a marker, there is no NULL.
// Requires: `fits_into_payload` holds for the type of `result`, and `payloads` has at most `STANDARD_VECTOR_SIZE`
// elements.
void write_values(std::span<const std::uint64_t> payloads, std::optional<Payload> null_marker, duckdb::Vector& result);

}  // namespace dse

#endif  // DSE_TUPLE_VALUES_H
