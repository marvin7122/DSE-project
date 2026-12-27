#include "packed_values.h"

#include <gtest/gtest.h>  // TEST

#include <array>     // std::array
#include <cstdint>   // std::int64_t, std::uint64_t
#include <limits>    // std::numeric_limits
#include <optional>  // std::optional
#include <ranges>    // std::views::zip
#include <span>      // std::span

namespace {

using dse::PackedColumn;
using dse::PackedLayout;
using dse::PackingRejection;
using dse::ValueRange;

//______________________________________________________________________________________
// Return the payload bits of a signed number.
constexpr std::uint64_t to_bits(std::int64_t value) { return static_cast<std::uint64_t>(value); }

//______________________________________________________________________________________
// Return the range of the signed numbers from `smallest` to `largest`.
constexpr std::optional<ValueRange> make_range(std::int64_t smallest, std::int64_t largest) {
  return ValueRange{.smallest_value = to_bits(smallest), .span = to_bits(largest) - to_bits(smallest)};
}

//______________________________________________________________________________________
// Return why the columns with `ranges` cannot share a word. A layout for them is a failure of the test.
PackingRejection get_rejection(std::span<const std::optional<ValueRange>> ranges) {
  const auto layout = PackedLayout::try_create(ranges);
  EXPECT_FALSE(layout.has_value());
  return layout.has_value() ? PackingRejection{} : layout.error();
}

//______________________________________________________________________________________
// Return the word that holds `values`, one per column of `layout`, where nothing stands for NULL. Return nothing if a
// column rejects its value or if two columns use the same bit.
std::optional<std::uint64_t> encode_word(const PackedLayout& layout,
                                         std::span<const std::optional<std::uint64_t>> values) {
  std::uint64_t word = 0;
  for (auto&& [column, value] : std::views::zip(layout.get_columns(), values)) {
    const std::optional<std::uint64_t> code =
        value.has_value() ? column.encode_value(*value) : std::optional{column.encode_null()};
    if (!code.has_value() || (word & *code) != 0U) {
      return std::nullopt;
    }
    word |= *code;
  }
  return word;
}

//______________________________________________________________________________________
// Check that the values of `values`, one per column of `layout`, come back out of one word. Nothing stands for NULL.
void expect_round_trip(const PackedLayout& layout, std::span<const std::optional<std::uint64_t>> values) {
  ASSERT_EQ(layout.get_columns().size(), values.size());
  const std::optional<std::uint64_t> word = encode_word(layout, values);
  if (!word.has_value()) {
    FAIL() << "A column rejected its value, or two columns use the same bit.";
  }
  for (auto&& [column, value] : std::views::zip(layout.get_columns(), values)) {
    EXPECT_EQ(column.decode(*word), value);
  }
}

using Values = std::array<std::optional<std::uint64_t>, 3>;

TEST(PackedValues, KeepsSignedValuesDatesAndASingleValue) {
  const std::array ranges{make_range(-1000, 1000), make_range(-25'000, 25'000), make_range(7, 7)};
  const auto layout = PackedLayout::try_create(ranges);
  ASSERT_TRUE(layout.has_value());
  expect_round_trip(*layout, Values{to_bits(-1000), to_bits(25'000), to_bits(7)});
  expect_round_trip(*layout, Values{to_bits(1000), to_bits(-25'000), std::nullopt});
  expect_round_trip(*layout, Values{std::nullopt, std::nullopt, std::nullopt});
  expect_round_trip(*layout, Values{to_bits(0), to_bits(0), to_bits(7)});
}

TEST(PackedValues, RejectsValuesOutsideOfTheRange) {
  const std::array ranges{make_range(-5, 5), make_range(100, 100)};
  const auto layout = PackedLayout::try_create(ranges);
  ASSERT_TRUE(layout.has_value());
  const PackedColumn& signed_column = layout->get_columns().front();
  const PackedColumn& single_value_column = layout->get_columns().back();
  EXPECT_FALSE(signed_column.encode_value(to_bits(-6)).has_value());
  EXPECT_FALSE(signed_column.encode_value(to_bits(6)).has_value());
  EXPECT_FALSE(signed_column.encode_value(to_bits(std::numeric_limits<std::int64_t>::min())).has_value());
  EXPECT_FALSE(single_value_column.encode_value(99).has_value());
  EXPECT_FALSE(single_value_column.encode_value(101).has_value());
  EXPECT_TRUE(single_value_column.encode_value(100).has_value());
}

TEST(PackedValues, FillsAllSixtyFourBits) {
  // 62 bits for the values and NULL of the first column, 1 bit for each of the other two.
  constexpr std::int64_t kLargest = (std::int64_t{1} << 62) - 2;
  const std::array ranges{make_range(0, kLargest), make_range(3, 3), make_range(-1, -1)};
  const auto layout = PackedLayout::try_create(ranges);
  ASSERT_TRUE(layout.has_value());
  expect_round_trip(*layout, Values{to_bits(kLargest), to_bits(3), std::nullopt});
  expect_round_trip(*layout, Values{std::nullopt, std::nullopt, to_bits(-1)});
}

TEST(PackedValues, RejectsColumnsThatNeedMoreThanSixtyFourBits) {
  constexpr std::int64_t kSmallest = std::numeric_limits<std::int64_t>::min();
  constexpr std::int64_t kLargest = std::numeric_limits<std::int64_t>::max();
  EXPECT_EQ(get_rejection(std::array{make_range(kSmallest, kLargest), make_range(0, 0)}),
            PackingRejection::kTooManyBits);
  // One value fewer than the full range: the codes need 64 bits, and the second column has no place.
  EXPECT_EQ(get_rejection(std::array{make_range(kSmallest, kLargest - 1), make_range(0, 0)}),
            PackingRejection::kTooManyBits);
  const auto range_of_32_bits = make_range(0, (std::int64_t{1} << 32) - 1);
  EXPECT_EQ(get_rejection(std::array{range_of_32_bits, range_of_32_bits}), PackingRejection::kTooManyBits);
}

TEST(PackedValues, RejectsUnknownRangesAndOtherColumnCounts) {
  const auto range = make_range(0, 1);
  EXPECT_EQ(get_rejection(std::array{range}), PackingRejection::kColumnCount);
  EXPECT_EQ(get_rejection(std::array{range, range, range, range}), PackingRejection::kColumnCount);
  EXPECT_EQ(get_rejection(std::array{range, std::optional<ValueRange>{}}), PackingRejection::kUnknownRange);
}

}  // namespace
