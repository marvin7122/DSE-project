#ifndef DSE_PACKED_VALUES_H
#define DSE_PACKED_VALUES_H

#include <array>     // std::array
#include <cstddef>   // std::size_t
#include <cstdint>   // std::uint64_t, std::uint8_t
#include <expected>  // std::expected
#include <optional>  // std::optional
#include <span>      // std::span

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
  kColumnCount,   // Fewer than two or more than `kLargestPackedColumnCount` columns.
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
  // Return the bits of the column that stand for `value`, or nothing if `value` is outside of the range.
  [[nodiscard]] std::optional<std::uint64_t> encode_value(std::uint64_t value) const {
    const std::uint64_t distance = value - smallest_value_;
    if (distance >= null_code_) {
      return std::nullopt;
    }
    return distance << shift_;
  }

  //______________________________________________________________________________________
  // Return the bits of the column that stand for NULL.
  [[nodiscard]] std::uint64_t encode_null() const { return null_code_ << shift_; }

  //______________________________________________________________________________________
  // Return the value that `word` holds in this column, or nothing for NULL.
  [[nodiscard]] std::optional<std::uint64_t> decode(std::uint64_t word) const {
    const std::uint64_t code = (word >> shift_) & mask_;
    if (code == null_code_) {
      return std::nullopt;
    }
    return smallest_value_ + code;
  }
};

//______________________________________________________________________________________________________________________
// Represents how the values of two or three columns share one word of 64 bits. Guarantee: the bits of the columns do
// not overlap, so that the bitwise or of one code per column holds all values.
class PackedLayout {
 private:
  std::array<PackedColumn, kLargestPackedColumnCount> columns_{};  // The first `column_count_` elements are used.
  std::size_t column_count_{0};                                    // From 2 to `kLargestPackedColumnCount`.

  //______________________________________________________________________________________
  // Construct the layout with the first `column_count` of `columns`.
  PackedLayout(const std::array<PackedColumn, kLargestPackedColumnCount>& columns, std::size_t column_count);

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
};

}  // namespace dse

#endif  // DSE_PACKED_VALUES_H
