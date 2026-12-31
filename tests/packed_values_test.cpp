#include "packed_values.h"

#include <gtest/gtest.h>  // TEST

#include <array>     // std::array
#include <cstdint>   // std::int64_t, std::uint64_t
#include <expected>  // std::expected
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
// Return the bits of `column` that stand for `value`, or nothing if `value` is outside of the range.
std::optional<std::uint64_t> encode_value(const PackedColumn& column, std::uint64_t value) {
  const std::uint64_t distance = column.measure_distance(value);
  if (!column.contains_distance(distance)) {
    return std::nullopt;
  }
  return column.encode_distance(distance);
}

//______________________________________________________________________________________
// Return the value that `word` holds in `column`, or nothing for NULL.
std::optional<std::uint64_t> decode_word(const PackedColumn& column, std::uint64_t word) {
  const std::array words{word};
  std::array<std::uint64_t, 1> values{};
  column.decode_values<std::uint64_t>(words, values);
  bool is_null = false;
  column.visit_nulls(words, [&is_null](std::size_t /*word_index*/) { is_null = true; });
  return is_null ? std::nullopt : std::optional{values.front()};
}

//______________________________________________________________________________________
// Return the word that holds `values`, one per column of `layout`, where nothing stands for NULL. Return nothing if a
// column rejects its value or if two columns use the same bit.
std::optional<std::uint64_t> encode_word(const PackedLayout& layout,
                                         std::span<const std::optional<std::uint64_t>> values) {
  std::uint64_t word = 0;
  for (auto&& [column, value] : std::views::zip(layout.get_columns(), values)) {
    const std::optional<std::uint64_t> code =
        value.has_value() ? encode_value(column, *value) : std::optional{column.encode_null()};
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
    EXPECT_EQ(decode_word(column, *word), value);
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
  EXPECT_FALSE(encode_value(signed_column, to_bits(-6)).has_value());
  EXPECT_FALSE(encode_value(signed_column, to_bits(6)).has_value());
  EXPECT_FALSE(encode_value(signed_column, to_bits(std::numeric_limits<std::int64_t>::min())).has_value());
  EXPECT_FALSE(encode_value(single_value_column, 99).has_value());
  EXPECT_FALSE(encode_value(single_value_column, 101).has_value());
  EXPECT_TRUE(encode_value(single_value_column, 100).has_value());
}

//______________________________________________________________________________________
// Check that `column` reads out of `words` NULL at every third place and `smallest_value + distances[i]` at every other
// place `i`.
template <typename T, std::size_t WordCount>
void expect_decoded(const PackedColumn& column, const std::array<std::uint64_t, WordCount>& words,
                    std::uint64_t smallest_value, const std::array<std::uint64_t, WordCount>& distances) {
  std::array<T, WordCount> values{};
  column.decode_values<T>(words, values);
  std::array<bool, WordCount> is_null{};
  column.visit_nulls(words, [&is_null](std::size_t null_index) { is_null.at(null_index) = true; });
  std::size_t word_index = 0;
  for (const auto& [value, distance, null_found] : std::views::zip(values, distances, is_null)) {
    EXPECT_EQ(null_found, word_index % 3 == 2) << "word " << word_index;
    if (!null_found) {
      EXPECT_EQ(value, static_cast<T>(smallest_value + distance)) << "word " << word_index;
    }
    ++word_index;
  }
}

//______________________________________________________________________________________
// Check that a column of the values from the smallest to the largest number of `T` comes back out of many words at
// once, with NULL at every third place, next to a column of one bit.
template <typename T>
void expect_column_of_type() {
  constexpr auto kSmallest = static_cast<std::uint64_t>(std::int64_t{std::numeric_limits<T>::min()});
  constexpr std::uint64_t kSpan = static_cast<std::uint64_t>(std::int64_t{std::numeric_limits<T>::max()}) - kSmallest;
  const std::array ranges{std::optional{ValueRange{.smallest_value = 0, .span = 0}},
                          std::optional{ValueRange{.smallest_value = kSmallest, .span = kSpan}}};
  const auto layout = PackedLayout::try_create(ranges);
  ASSERT_TRUE(layout.has_value());
  const PackedColumn& column = layout->get_columns().back();
  constexpr std::size_t kWordCount = 100;  // More than one vector register holds, and a rest.
  std::array<std::uint64_t, kWordCount> words{};
  std::array<std::uint64_t, kWordCount> distances{};
  std::size_t word_index = 0;
  for (auto&& [word, distance] : std::views::zip(words, distances)) {
    // Both ends of the range, and numbers in between.
    distance = word_index % 2 == 0 ? word_index % (kSpan + 1) : kSpan - (word_index % (kSpan + 1));
    word = word_index % 3 == 2 ? column.encode_null() : column.encode_distance(distance);
    ++word_index;
  }
  expect_decoded<T>(column, words, kSmallest, distances);
}

TEST(PackedValues, DecodesManyWordsOfEveryType) {
  expect_column_of_type<bool>();
  expect_column_of_type<std::int8_t>();
  expect_column_of_type<std::uint8_t>();
  expect_column_of_type<std::int16_t>();
  expect_column_of_type<std::uint16_t>();
  expect_column_of_type<std::int32_t>();
  expect_column_of_type<std::uint32_t>();
}

TEST(PackedValues, DecodesTheEndsOfSixtyFourBits) {
  constexpr std::int64_t kSmallest = std::numeric_limits<std::int64_t>::min();
  constexpr std::int64_t kLargest = std::numeric_limits<std::int64_t>::max();
  const std::array ranges{make_range(kSmallest, kSmallest + 1000), make_range(kLargest - 1000, kLargest)};
  const auto layout = PackedLayout::try_create(ranges);
  ASSERT_TRUE(layout.has_value());
  expect_round_trip(*layout, std::array<std::optional<std::uint64_t>, 2>{to_bits(kSmallest), to_bits(kLargest)});
  expect_round_trip(*layout,
                    std::array<std::optional<std::uint64_t>, 2>{to_bits(kSmallest + 1000), to_bits(kLargest - 1000)});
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
  EXPECT_EQ(get_rejection(std::span<const std::optional<ValueRange>>{}), PackingRejection::kColumnCount);
  EXPECT_EQ(get_rejection(std::array{range, range, range, range}), PackingRejection::kColumnCount);
  EXPECT_EQ(get_rejection(std::array{range, std::optional<ValueRange>{}}), PackingRejection::kUnknownRange);
}

TEST(PackedValues, CountsTheBitsOfOneAndOfSeveralColumns) {
  // 0 to 6 and NULL need 3 bits, 0 to 7 and NULL need 4.
  const std::expected<PackedLayout, PackingRejection> one = PackedLayout::try_create(std::array{make_range(0, 6)});
  ASSERT_TRUE(one.has_value());
  EXPECT_EQ(one->get_bit_count(), 3U);
  const std::expected<PackedLayout, PackingRejection> two =
      PackedLayout::try_create(std::array{make_range(0, 6), make_range(0, 7)});
  ASSERT_TRUE(two.has_value());
  EXPECT_EQ(two->get_bit_count(), 7U);
}

}  // namespace
