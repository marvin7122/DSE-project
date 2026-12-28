#ifndef DSE_KEY_PACKING_H
#define DSE_KEY_PACKING_H

#include <bit>       // std::countl_zero
#include <cassert>   // assert
#include <cstddef>   // std::size_t
#include <cstdint>   // std::uint64_t
#include <optional>  // std::optional
#include <ranges>    // std::views::iota
#include <span>      // std::span
#include <vector>    // std::vector

#include "duckdb.hpp"
#include "duckdb/planner/joinside.hpp"  // duckdb::JoinCondition
#include "join_tuple.h"                 // dse::JoinKey
#include "packed_values.h"              // dse::ValueRange

namespace dse {

// Represents the place of one key column in a `JoinKey` that holds several columns: the distance of a value from
// `smallest_value`, moved to the left by `shift` bits. The default holds every value of a single column unchanged.
struct KeyPart {
  std::uint64_t smallest_value{0};        // The smallest value with a match, converted like a `JoinKey`.
  std::uint64_t span{~std::uint64_t{0}};  // The distance of the largest value with a match from the smallest.
  unsigned shift{0};                      // The number of bits below this part; less than 64.

  //______________________________________________________________________________________
  // Return the value of this column, converted like a `JoinKey`, from `key_bits`. Requires: `key_bits` is the key of
  // a row that can have a match.
  [[nodiscard]] std::uint64_t unpack(std::uint64_t key_bits) const {
    // The part has as many bits as `span` needs; a column with a single value has none.
    const std::uint64_t part_mask = span == 0 ? 0 : ~std::uint64_t{0} >> std::countl_zero(span);
    const std::uint64_t distance = (key_bits >> shift) & part_mask;
    assert(distance <= span && "The key holds a value outside of the range of its column.");
    return smallest_value + distance;
  }
};

// Represents one key column of a join.
struct KeyColumn {
  duckdb::idx_t probe_column{};  // The column in the chunks of the probe side.
  duckdb::idx_t build_column{};  // The column in the chunks of the build side.
  KeyPart part{};                // The place of its values in the `JoinKey`.
};

//______________________________________________________________________________________________________________________
// Return the range of the values that `statistics` describe, for a column of the physical type `type`, or nothing if
// the statistics do not give it. Requires: `is_supported_key_type(type)`.
[[nodiscard]] std::optional<ValueRange> find_statistics_range(const duckdb::BaseStatistics& statistics,
                                                              duckdb::PhysicalType type);

//______________________________________________________________________________________________________________________
// Return the parts of a `JoinKey` for the key columns of `conditions`, element `c` for condition `c`, or nothing if the
// columns do not fit into 64 bits together. A single column always fits.
//
// The ranges come from DuckDB's statistics, which can be narrower than the values of a side, because DuckDB leaves out
// values that the other side does not have. A row outside of a range therefore has no match and must be dropped.
// Requires: every condition compares two columns of the same supported type with `=`.
[[nodiscard]] std::optional<std::vector<KeyPart>> choose_key_parts(
    const duckdb::vector<duckdb::JoinCondition>& conditions);

// Represents the packed keys of the rows of one chunk.
class PackedKeys {
 private:
  static constexpr std::uint64_t kCanMatch = ~std::uint64_t{0};  // All bits are set.
  static constexpr std::uint64_t kCannotMatch = 0;               // No bit is set.

  std::vector<std::uint64_t> key_bits_{};  // `key_bits_[r]` = the key of row `r`; meaningless without a match.
  // `match_masks_[r]` = `kCanMatch` if row `r` can have a match, or else `kCannotMatch`. The masks have the size of the
  // keys, so that one SIMD instruction handles as many masks as keys.
  std::vector<std::uint64_t> match_masks_{};

  //______________________________________________________________________________________
  // Add the values of `column` as the part `part` to the keys of all rows.
  void add_column(duckdb::Vector& column, const KeyPart& part);

 public:
  //______________________________________________________________________________________
  // Replace the keys by the ones of the rows of `chunk`. `side` selects the columns of the probe or the build side.
  void read_chunk(duckdb::DataChunk& chunk, std::span<const KeyColumn> key_columns, duckdb::idx_t KeyColumn::*side);

  //______________________________________________________________________________________
  // Return whether row `row_index` can have a match: no key column is NULL or outside of its range.
  [[nodiscard]] bool can_match(std::size_t row_index) const { return match_masks_[row_index] != kCannotMatch; }

  //______________________________________________________________________________________
  // Return the key of row `row_index`, or `absent_key` if the row has no match because of NULL or its range.
  [[nodiscard]] JoinKey get_key_or(std::size_t row_index, JoinKey absent_key) const {
    return match_masks_[row_index] != kCannotMatch ? JoinKey{key_bits_[row_index]} : absent_key;
  }

  //______________________________________________________________________________________
  // Call `on_key(row_index, key)` for every row that can have a match.
  template <typename OnKey>
  void visit(OnKey on_key) const {
    for (const std::size_t row_index : std::views::iota(std::size_t{0}, key_bits_.size())) {
      if (match_masks_[row_index] != kCannotMatch) {
        on_key(row_index, JoinKey{key_bits_[row_index]});
      }
    }
  }
};

}  // namespace dse

#endif  // DSE_KEY_PACKING_H
