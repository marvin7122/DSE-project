#include "packed_values.h"

#include <bit>      // std::bit_width
#include <cassert>  // assert
#include <limits>   // std::numeric_limits
#include <ranges>   // std::views::zip

namespace dse {

namespace {

constexpr unsigned kWordBits = 64;

}  // namespace

//______________________________________________________________________________________________________________________
PackedColumn::PackedColumn(const ValueRange& range, unsigned shift)
    : smallest_value_{range.smallest_value},
      null_code_{range.span + 1},
      mask_{(std::uint64_t{1} << static_cast<unsigned>(std::bit_width(range.span + 1))) - 1},
      shift_{shift} {
  assert(std::bit_width(range.span + 1) > 0 && std::bit_width(range.span + 1) < static_cast<int>(kWordBits) &&
         "A packed column needs from 1 to 63 bits, because another column needs a bit, too.");
  assert(shift + static_cast<unsigned>(std::bit_width(range.span + 1)) <= kWordBits && "The column leaves the word.");
}

//______________________________________________________________________________________________________________________
PackedLayout::PackedLayout(const std::array<PackedColumn, kLargestPackedColumnCount>& columns, std::size_t column_count,
                           unsigned bit_count)
    : columns_{columns}, column_count_{column_count}, bit_count_{bit_count} {
  assert(column_count >= 1 && column_count <= kLargestPackedColumnCount && "A layout has one to three columns.");
  assert(bit_count >= column_count && bit_count <= kWordBits && "Every column takes a bit of the word.");
}

//______________________________________________________________________________________________________________________
std::expected<PackedLayout, PackingRejection> PackedLayout::try_create(
    std::span<const std::optional<ValueRange>> ranges) {
  if (ranges.empty() || ranges.size() > kLargestPackedColumnCount) {
    return std::unexpected{PackingRejection::kColumnCount};
  }
  std::array<PackedColumn, kLargestPackedColumnCount> columns{};
  unsigned used_bits = 0;
  // `zip` ends with the ranges, of which there are at most as many as columns.
  for (auto&& [column, range] : std::views::zip(columns, ranges)) {
    if (!range.has_value()) {
      return std::unexpected{PackingRejection::kUnknownRange};
    }
    // The column needs one code per value and one for NULL, `span + 2` codes, so the largest code is `span + 1`.
    if (range->span == std::numeric_limits<std::uint64_t>::max()) {
      return std::unexpected{PackingRejection::kTooManyBits};
    }
    const auto column_bits = static_cast<unsigned>(std::bit_width(range->span + 1));
    // Every other column needs at least one bit, so a column of 64 bits never fits.
    if (column_bits >= kWordBits || used_bits + column_bits > kWordBits) {
      return std::unexpected{PackingRejection::kTooManyBits};
    }
    column = PackedColumn{*range, used_bits};
    used_bits += column_bits;
  }
  return PackedLayout{columns, ranges.size(), used_bits};
}

}  // namespace dse
