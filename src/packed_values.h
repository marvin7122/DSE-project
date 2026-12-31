#ifndef DSE_PACKED_VALUES_H
#define DSE_PACKED_VALUES_H

#include <algorithm>  // std::ranges::transform
#include <array>      // std::array
#include <cassert>    // assert
#include <concepts>   // std::integral
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint64_t, std::uint8_t
#include <expected>   // std::expected
#include <optional>   // std::optional
#include <span>       // std::span

namespace dse {

// The most columns that one word holds: as many values as a build tuple of 32 bytes.
inline constexpr std::size_t kLargestPackedColumnCount = 3;

// Represents the values that an integer column can have, as the 64 bits of a payload: every number from
// `smallest_value` to `smallest_value + span`, counted modulo 2^64, so that negative numbers need no case of their own.
struct ValueRange {
  std::uint64_t smallest_value{};  // Every 64-bit pattern is legal.
  std::uint64_t span{};            // The distance of the largest value from the smallest; every number is legal.
};

// Why some columns cannot be stored in one word.
enum class PackingRejection : std::uint8_t {
  kColumnCount,   // No column or more than `kLargestPackedColumnCount` columns.
  kUnknownRange,  // The values of a column are not known.
  kTooManyBits,   // The codes of all columns need more than 64 bits.
};

// Represents the place of one column in a packed word. The column takes the bits from `shift_` on and holds there the
// distance of a value from the smallest one, or the code of NULL, which is one more than the largest distance.
class PackedColumn {
 private:
  std::uint64_t smallest_value_{};  // The value with the distance 0.
  std::uint64_t null_code_{1};      // The code of NULL, which is also the number of different values.
  std::uint64_t mask_{1};           // All bits of a code are set.
  unsigned shift_{0};               // The number of bits below the column; less than 64.

  //______________________________________________________________________________________
  // Construct the column of the values in `range` behind `shift` bits of other columns.
  PackedColumn(const ValueRange& range, unsigned shift);

  // Friend: only `PackedLayout` places columns so that they do not overlap.
  friend class PackedLayout;

 public:
  //______________________________________________________________________________________
  // Construct the column with the single value 0 in the lowest bit, the unused element of a layout.
  PackedColumn() = default;

  //______________________________________________________________________________________
  // Return the distance of `value` from the smallest value of the range, counted modulo 2^64. The value is inside of
  // the range exactly if `contains_distance` holds for the distance.
  [[nodiscard]] std::uint64_t measure_distance(std::uint64_t value) const { return value - smallest_value_; }

  //______________________________________________________________________________________
  // Return whether `distance` belongs to a value of the range.
  [[nodiscard]] bool contains_distance(std::uint64_t distance) const { return distance < null_code_; }

  //______________________________________________________________________________________
  // Return the bits of the column that stand for the value with `distance`. For a distance outside of the range, the
  // bits stand for no value and can reach into other columns.
  [[nodiscard]] std::uint64_t encode_distance(std::uint64_t distance) const { return distance << shift_; }

  //______________________________________________________________________________________
  // Return the bits of the column that stand for NULL.
  [[nodiscard]] std::uint64_t encode_null() const { return null_code_ << shift_; }

  //______________________________________________________________________________________
  // Write to `values[i]` the value that `words[i]` holds in this column. Where a word holds NULL, the written value
  // means nothing; `visit_nulls` finds these places. Requires: both lists have the same size.
  //
  // Optimization E100: one loop without a branch over plain integers, which the compiler turns into vector
  // instructions. Source: GCC auto-vectorization, https://gcc.gnu.org/projects/tree-ssa/vectorization.html. Evidence:
  // research/experiments/100-cheaper-unpacking/.
  template <std::integral T>
  void decode_values(std::span<const std::uint64_t> words, std::span<T> values) const {
    assert(words.size() == values.size() && "Every word needs one place for its value.");
    // Local copies, so that the compiler need not expect that a written value changes the description of the column.
    const std::uint64_t smallest_value = smallest_value_;
    const std::uint64_t mask = mask_;
    const unsigned shift = shift_;
    std::ranges::transform(words, values.begin(), [smallest_value, mask, shift](std::uint64_t word) {
      return static_cast<T>(smallest_value + ((word >> shift) & mask));
    });
  }

  //______________________________________________________________________________________
  // Call `on_null(i)` for every `i`, in ascending order, for which `words[i]` holds NULL in this column.
  template <typename OnNull>
  void visit_nulls(std::span<const std::uint64_t> words, OnNull on_null) const {
    const std::uint64_t null_bits = encode_null();
    const std::uint64_t column_bits = mask_ << shift_;
    std::size_t word_index = 0;
    for (const std::uint64_t word : words) {
      if ((word & column_bits) == null_bits) {
        on_null(word_index);
      }
      ++word_index;
    }
  }
};

// Represents whether a column of packed words holds NULL in at least one of them.
enum class NullPresence : std::uint8_t { kNone, kSome };

//______________________________________________________________________________________________________________________
// Represents how the values of one to three columns share one word of 64 bits. Guarantee: the bits of the columns do
// not overlap, so that the bitwise or of one code per column holds all values.
class PackedLayout {
 private:
  std::array<PackedColumn, kLargestPackedColumnCount> columns_{};  // The first `column_count_` elements are used.
  std::size_t column_count_{0};                                    // From 1 to `kLargestPackedColumnCount`.
  unsigned bit_count_{0};                                          // The bits of all columns, the lowest of the word.

  //______________________________________________________________________________________
  // Construct the layout with the first `column_count` of `columns`, which take `bit_count` bits together.
  PackedLayout(const std::array<PackedColumn, kLargestPackedColumnCount>& columns, std::size_t column_count,
               unsigned bit_count);

 public:
  //______________________________________________________________________________________
  // Return the layout of the columns with the values in `ranges`, element `c` for column `c`, where nothing stands for
  // values that are not known. If there is none, return the reason; the number of columns is checked first, then the
  // columns in their order.
  [[nodiscard]] static std::expected<PackedLayout, PackingRejection> try_create(
      std::span<const std::optional<ValueRange>> ranges);

  //______________________________________________________________________________________
  // Return the columns, in the order of the ranges.
  [[nodiscard]] std::span<const PackedColumn> get_columns() const { return std::span{columns_}.first(column_count_); }

  //______________________________________________________________________________________
  // Return how many of the lowest bits of a word the columns take.
  [[nodiscard]] unsigned get_bit_count() const { return bit_count_; }
};

}  // namespace dse

#endif  // DSE_PACKED_VALUES_H
