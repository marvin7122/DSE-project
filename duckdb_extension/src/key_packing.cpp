#include "key_packing.h"

#include <bit>         // std::bit_width
#include <cassert>     // assert
#include <functional>  // std::identity

#include "duckdb/storage/statistics/numeric_stats.hpp"  // duckdb::NumericStats
#include "key_types.h"                                  // dse::call_with_key_type

namespace dse {

namespace {

//______________________________________________________________________________________
// Return the range of the build key of `condition` as a part with the shift 0, or nothing if DuckDB does not know it.
std::optional<KeyPart> find_key_range(const duckdb::JoinCondition& condition) {
  const auto& statistics = condition.GetRightStats();
  if (statistics == nullptr) {
    return std::nullopt;
  }
  return find_statistics_range(*statistics, condition.GetRHS().GetReturnType().InternalType())
      .transform(
          [](const ValueRange& range) { return KeyPart{.smallest_value = range.smallest_value, .span = range.span}; });
}

}  // namespace

//______________________________________________________________________________________________________________________
std::optional<ValueRange> find_statistics_range(const duckdb::BaseStatistics& statistics, duckdb::PhysicalType type) {
  assert(is_supported_key_type(type) && "find_statistics_range() got a type that is not an integer type.");
  if (statistics.GetType().InternalType() != type || !duckdb::NumericStats::HasMinMax(statistics)) {
    return std::nullopt;
  }
  std::optional<ValueRange> range{};
  call_with_key_type(type, [&]<typename T>() {
    const T smallest_value = duckdb::NumericStats::GetMin<T>(statistics);
    const T largest_value = duckdb::NumericStats::GetMax<T>(statistics);
    if (smallest_value <= largest_value) {
      // The subtraction is exact for negative numbers, too, because it wraps around modulo 2^64.
      range =
          ValueRange{.smallest_value = static_cast<std::uint64_t>(smallest_value),
                     .span = static_cast<std::uint64_t>(largest_value) - static_cast<std::uint64_t>(smallest_value)};
    }
  });
  return range;
}

//______________________________________________________________________________________________________________________
std::optional<std::vector<KeyPart>> choose_key_parts(const duckdb::vector<duckdb::JoinCondition>& conditions) {
  assert(!conditions.empty() && "A join on keys needs a condition.");
  if (conditions.size() == 1) {
    return std::vector<KeyPart>{KeyPart{}};
  }
  constexpr unsigned kKeyBits = 64;
  std::vector<KeyPart> parts{};
  parts.reserve(conditions.size());
  unsigned used_bits = 0;
  for (const duckdb::JoinCondition& condition : conditions) {
    std::optional<KeyPart> part = find_key_range(condition);
    if (!part.has_value()) {
      return std::nullopt;
    }
    const auto part_bits = static_cast<unsigned>(std::bit_width(part->span));
    if (used_bits + part_bits > kKeyBits) {
      return std::nullopt;
    }
    // A column with a single value takes no bits. Its shift must stay below 64, also behind a part of 64 bits.
    part->shift = part_bits == 0 ? 0 : used_bits;
    used_bits += part_bits;
    parts.push_back(*part);
  }
  return parts;
}

//______________________________________________________________________________________________________________________
void PackedKeys::add_column(duckdb::Vector& column, const KeyPart& part) {
  duckdb::UnifiedVectorFormat column_format{};
  column.ToUnifiedFormat(column_format);
  call_with_key_type(column.GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(column_format);
    // Add the value with the index `get_value_index(r)` to the key of every row `r`, if `is_valid(index)` holds.
    const auto add_values = [values, part, keys = std::span{key_bits_}, masks = std::span{match_masks_}](
                                auto get_value_index, auto is_valid) {
      for (const std::size_t row_index : std::views::iota(std::size_t{0}, keys.size())) {
        const std::size_t value_index = get_value_index(row_index);
        // The value of a row with NULL is not defined, but it can be read. Negative numbers keep their sign bits, as in
        // `find_key_range`.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-signed-char-misuse)
        const std::uint64_t distance = static_cast<std::uint64_t>(values[value_index]) - part.smallest_value;
        keys[row_index] |= distance << part.shift;
        masks[row_index] &= is_valid(value_index) && distance <= part.span ? kCanMatch : kCannotMatch;
      }
    };
    // Optimization E080: the compiler does not separate the cases by itself, and the plain one can use SIMD.
    // Evidence: research/experiments/080-key-packing/.
    const auto get_listed_index = [&column_format](std::size_t row_index) -> std::size_t {
      return column_format.sel->get_index(row_index);
    };
    const auto is_always_valid = [](std::size_t /*value_index*/) { return true; };
    if (column_format.validity.CanHaveNull()) {
      add_values(get_listed_index,
                 [&column_format](std::size_t value_index) { return column_format.validity.RowIsValid(value_index); });
    } else if (column_format.sel->IsSet()) {
      add_values(get_listed_index, is_always_valid);
    } else {
      add_values(std::identity{}, is_always_valid);
    }
  });
}

//______________________________________________________________________________________________________________________
void PackedKeys::read_chunk(duckdb::DataChunk& chunk, std::span<const KeyColumn> key_columns,
                            duckdb::idx_t KeyColumn::*side) {
  key_bits_.assign(chunk.size(), 0);
  match_masks_.assign(chunk.size(), kCanMatch);
  for (const KeyColumn& key_column : key_columns) {
    add_column(chunk.data[key_column.*side], key_column.part);
  }
}

}  // namespace dse
