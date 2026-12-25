#include "tuple_values.h"

#include <bit>          // std::bit_cast
#include <cassert>      // assert
#include <concepts>     // std::same_as
#include <ranges>       // std::views::zip
#include <type_traits>  // std::is_integral_v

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
void append_value_tuples(const duckdb::Vector& column, const duckdb::SelectionVector& rows,
                         std::span<const JoinKey> keys, std::vector<std::vector<RowTuple>>& tuple_blocks,
                         std::vector<TuplePosition>& null_positions) {
  assert(!tuple_blocks.empty() && "The caller must provide the block for the tuples.");
  std::vector<RowTuple>& tuple_block = tuple_blocks.back();
  duckdb::UnifiedVectorFormat values{};
  column.ToUnifiedFormat(values);
  call_with_value_type(column.GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const value_data = duckdb::UnifiedVectorFormat::GetData<T>(values);
    duckdb::idx_t key_index = 0;
    for (const JoinKey key : keys) {
      const duckdb::idx_t value_index = values.sel->get_index(rows.get_index(key_index));
      const bool is_null = !values.validity.RowIsValid(value_index);
      if (is_null) {
        null_positions.push_back(
            TuplePosition{.block_index = tuple_blocks.size() - 1, .tuple_index = tuple_block.size()});
      }
      // The memory of a NULL can be uninitialized, so it is not read.
      const T value =
          is_null ? T{} : value_data[value_index];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
      tuple_block.push_back(RowTuple{.key = key, .payload = Payload{convert_to_payload(value)}});
      ++key_index;
    }
  });
}

//______________________________________________________________________________________________________________________
std::vector<std::vector<NullableValue>> move_values_out_of_tuples(std::vector<std::vector<RowTuple>>& tuple_blocks,
                                                                  std::span<const TuplePosition> null_positions,
                                                                  WorkerTeam& team) {
  std::vector<std::vector<NullableValue>> value_blocks(tuple_blocks.size());
  team.run_jobs(tuple_blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    std::vector<RowTuple>& tuple_block = tuple_blocks[block_index];
    std::vector<NullableValue>& value_block = value_blocks[block_index];
    // The list gets its final size first, because the tuples refer to its elements.
    value_block.resize(tuple_block.size());
    for (auto [tuple, value] : std::views::zip(tuple_block, value_block)) {
      value.bits = tuple.payload.bits;
      tuple.payload = Payload{std::bit_cast<std::uint64_t>(&value)};
    }
  });
  for (const TuplePosition& position : null_positions) {
    value_blocks.at(position.block_index).at(position.tuple_index).is_null = true;
  }
  return value_blocks;
}

//______________________________________________________________________________________________________________________
void write_values(std::span<const std::uint64_t> payloads, ValuePayload payload_kind, duckdb::Vector& result) {
  assert(payloads.size() <= STANDARD_VECTOR_SIZE && "The values must fit into one vector.");
  call_with_value_type(result.GetType().InternalType(), [&]<typename T>() {
    const std::span<T> values{duckdb::FlatVector::GetDataMutable<T>(result), payloads.size()};
    if (payload_kind == ValuePayload::kValue) {
      for (auto [value, payload] : std::views::zip(values, payloads)) {
        value = convert_to_value<T>(payload);
      }
      return;
    }
    duckdb::idx_t row_index = 0;
    for (auto [value, payload] : std::views::zip(values, payloads)) {
      const NullableValue& nullable_value = *std::bit_cast<const NullableValue*>(payload);
      value = convert_to_value<T>(nullable_value.bits);
      if (nullable_value.is_null) {
        duckdb::FlatVector::SetNull(result, row_index, true);
      }
      ++row_index;
    }
  });
  duckdb::FlatVector::SetSize(result, payloads.size());
}

}  // namespace dse
