#include "tuple_values.h"

#include <algorithm>    // std::max, std::ranges::any_of, std::ranges::transform
#include <atomic>       // std::atomic, std::memory_order_relaxed
#include <bit>          // std::bit_cast
#include <cassert>      // assert
#include <concepts>     // std::same_as
#include <expected>     // std::unexpected
#include <ranges>       // std::views::zip
#include <type_traits>  // std::is_integral_v

#include "key_types.h"     // dse::NarrowTuple, dse::WideTuple, dse::call_with_key_type, dse::is_supported_key_type
#include "tuple_blocks.h"  // dse::split_into_ranges

namespace dse {

namespace {

//______________________________________________________________________________________
// Call `function.template operator()<T>()` for the C++ type `T` of the physical type `type`.
// Requires: `fits_into_payload(type)`.
template <typename Function>
void call_with_value_type(duckdb::PhysicalType type, Function function) {
  switch (type) {
    case duckdb::PhysicalType::BOOL:
      return function.template operator()<bool>();
    case duckdb::PhysicalType::FLOAT:
      return function.template operator()<float>();
    case duckdb::PhysicalType::DOUBLE:
      return function.template operator()<double>();
    default:
      return call_with_key_type(type, function);
  }
}

//______________________________________________________________________________________
// Return the bits of `value` as a payload.
template <typename T>
std::uint64_t convert_to_payload(T value) {
  if constexpr (std::is_integral_v<T>) {
    return static_cast<std::uint64_t>(value);
  } else if constexpr (std::same_as<T, float>) {
    return std::bit_cast<std::uint32_t>(value);
  } else {
    return std::bit_cast<std::uint64_t>(value);
  }
}

//______________________________________________________________________________________
// Return the value whose payload is `bits`; undo `convert_to_payload<T>`.
template <typename T>
T convert_to_value(std::uint64_t bits) {
  if constexpr (std::is_integral_v<T>) {
    return static_cast<T>(bits);
  } else if constexpr (std::same_as<T, float>) {
    return std::bit_cast<float>(static_cast<std::uint32_t>(bits));
  } else {
    return std::bit_cast<T>(bits);
  }
}

}  // namespace

//______________________________________________________________________________________________________________________
bool fits_into_payload(duckdb::PhysicalType type) {
  return is_supported_key_type(type) || type == duckdb::PhysicalType::BOOL || type == duckdb::PhysicalType::FLOAT ||
         type == duckdb::PhysicalType::DOUBLE;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
std::vector<std::size_t> write_tuple_values(const duckdb::Vector& column, const duckdb::SelectionVector& rows,
                                            std::size_t value_index, std::span<Tuple> tuples) {
  std::vector<std::size_t> null_indices{};
  duckdb::UnifiedVectorFormat values{};
  column.ToUnifiedFormat(values);
  call_with_value_type(column.GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const value_data = duckdb::UnifiedVectorFormat::GetData<T>(values);
    std::size_t tuple_index = 0;
    for (Tuple& tuple : tuples) {
      const duckdb::idx_t row_index = values.sel->get_index(rows.get_index(tuple_index));
      const bool is_null = !values.validity.RowIsValid(row_index);
      if (is_null) {
        null_indices.push_back(tuple_index);
      }
      // The memory of a NULL can be uninitialized, so it is not read.
      const T value = is_null ? T{} : value_data[row_index];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
      get_value(tuple, value_index) = convert_to_payload(value);
      ++tuple_index;
    }
  });
  return null_indices;
}

//______________________________________________________________________________________________________________________
std::expected<NullPresence, ValueOutOfRange> write_packed_values(const duckdb::Vector& column,
                                                                 const duckdb::SelectionVector& rows,
                                                                 const PackedColumn& place,
                                                                 std::span<NarrowTuple> tuples) {
  // The largest distance of a value from the smallest one of the range. One check after the loop replaces one per
  // value: if this distance is inside of the range, all are.
  std::uint64_t largest_distance = 0;
  NullPresence nulls = NullPresence::kNone;
  duckdb::UnifiedVectorFormat values{};
  column.ToUnifiedFormat(values);
  call_with_value_type(column.GetType().InternalType(), [&]<typename T>() {
    if constexpr (std::is_integral_v<T>) {
      // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
      const T* const value_data = duckdb::UnifiedVectorFormat::GetData<T>(values);
      const auto pack = [&](std::size_t value_index, NarrowTuple& tuple) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        const std::uint64_t distance = place.measure_distance(convert_to_payload(value_data[value_index]));
        largest_distance = std::max(largest_distance, distance);
        tuple.payload.bits |= place.encode_distance(distance);
      };
      std::size_t tuple_index = 0;
      if (!values.validity.CanHaveNull()) {
        for (NarrowTuple& tuple : tuples) {
          pack(values.sel->get_index(rows.get_index(tuple_index)), tuple);
          ++tuple_index;
        }
        return;
      }
      for (NarrowTuple& tuple : tuples) {
        const duckdb::idx_t value_index = values.sel->get_index(rows.get_index(tuple_index));
        ++tuple_index;
        // The memory of a NULL can be uninitialized, so it is not read.
        if (!values.validity.RowIsValid(value_index)) {
          tuple.payload.bits |= place.encode_null();
          nulls = NullPresence::kSome;
          continue;
        }
        pack(value_index, tuple);
      }
    } else {
      assert(false && "`PackedLayout` is chosen for integer columns only.");
    }
  });
  if (!place.contains_distance(largest_distance)) {
    return std::unexpected{ValueOutOfRange{}};
  }
  return nulls;
}

//______________________________________________________________________________________________________________________
void read_packed_values(std::span<const std::uint64_t> words, const PackedColumn& place, NullPresence nulls,
                        duckdb::Vector& result) {
  assert(words.size() <= STANDARD_VECTOR_SIZE && "The values must fit into one vector.");
  call_with_value_type(result.GetType().InternalType(), [&]<typename T>() {
    if constexpr (std::is_integral_v<T>) {
      const std::span<T> values{duckdb::FlatVector::GetDataMutable<T>(result), words.size()};
      place.decode_values(words, values);
      if (nulls == NullPresence::kSome) {
        place.visit_nulls(words, [&result, values](std::size_t row_index) {
          // Nothing reads the value of a NULL, but 0 is a legal value of every type, also of an index into a list.
          values[row_index] = T{};
          duckdb::FlatVector::SetNull(result, row_index, true);
        });
      }
    } else {
      assert(false && "`PackedLayout` is chosen for integer columns only.");
    }
  });
  duckdb::FlatVector::SetSize(result, words.size());
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
Payload mark_nulls(std::span<const std::span<Tuple>> tuple_blocks, std::span<const TuplePosition> null_positions,
                   std::size_t value_index, WorkerTeam& team) {
  assert(!null_positions.empty() && "A column without NULL needs no marker.");
  // The tuples have far fewer than 2^64 different values, so the search ends, usually with the first candidate.
  constexpr std::uint64_t kFirstCandidate = 0x9e37'79b9'7f4a'7c15;  // An arbitrary odd number with many different bits.
  Payload null_marker{kFirstCandidate};
  const std::vector<std::span<Tuple>> tuple_ranges = split_into_ranges(tuple_blocks);
  const auto is_marker_in_use = [&tuple_ranges, value_index, &team, &null_marker] {
    std::atomic<bool> is_in_use{false};
    team.run_jobs(tuple_ranges.size(), [&](std::size_t /*worker_index*/, std::size_t range_index) {
      if (std::ranges::any_of(tuple_ranges[range_index], [value_index, null_marker](Tuple& tuple) {
            return get_value(tuple, value_index) == null_marker.bits;
          })) {
        is_in_use.store(true, std::memory_order_relaxed);
      }
    });
    return is_in_use.load(std::memory_order_relaxed);
  };
  while (is_marker_in_use()) {
    null_marker.bits += kFirstCandidate;  // The number is odd, so the candidates do not repeat.
  }
  for (const TuplePosition& position : null_positions) {
    assert(position.block_index < tuple_blocks.size() &&
           position.tuple_index < tuple_blocks[position.block_index].size() &&
           "A position of a NULL must name a tuple of the blocks.");
    get_value(tuple_blocks[position.block_index][position.tuple_index], value_index) = null_marker.bits;
  }
  return null_marker;
}

//______________________________________________________________________________________________________________________
void write_values(std::span<const std::uint64_t> payloads, std::optional<Payload> null_marker, duckdb::Vector& result) {
  assert(payloads.size() <= STANDARD_VECTOR_SIZE && "The values must fit into one vector.");
  call_with_value_type(result.GetType().InternalType(), [&]<typename T>() {
    const std::span<T> values{duckdb::FlatVector::GetDataMutable<T>(result), payloads.size()};
    std::ranges::transform(payloads, values.begin(), convert_to_value<T>);
  });
  if (null_marker.has_value()) {
    duckdb::idx_t row_index = 0;
    for (const std::uint64_t payload : payloads) {
      if (payload == null_marker->bits) {
        duckdb::FlatVector::SetNull(result, row_index, true);
      }
      ++row_index;
    }
  }
  duckdb::FlatVector::SetSize(result, payloads.size());
}

// The functions are compiled here for the two kinds of build tuples.
template std::vector<std::size_t> write_tuple_values(const duckdb::Vector&, const duckdb::SelectionVector&, std::size_t,
                                                     std::span<NarrowTuple>);
template std::vector<std::size_t> write_tuple_values(const duckdb::Vector&, const duckdb::SelectionVector&, std::size_t,
                                                     std::span<WideTuple>);
template Payload mark_nulls(std::span<const std::span<NarrowTuple>>, std::span<const TuplePosition>, std::size_t,
                            WorkerTeam&);
template Payload mark_nulls(std::span<const std::span<WideTuple>>, std::span<const TuplePosition>, std::size_t,
                            WorkerTeam&);

}  // namespace dse
