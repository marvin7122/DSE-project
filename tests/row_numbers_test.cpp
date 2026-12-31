#include "row_numbers.h"

#include <gtest/gtest.h>  // TEST

#include <algorithm>  // std::ranges::sort, std::ranges::adjacent_find
#include <array>      // std::array
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint64_t, std::uintptr_t
#include <optional>   // std::optional
#include <ranges>     // std::views::iota, std::views::zip
#include <thread>     // std::jthread
#include <vector>     // std::vector

namespace {

using dse::kRowPlaceBits;
using dse::kSegmentRowCount;
using dse::RowNumberCursor;
using dse::RowNumberPlace;
using dse::RowSegments;

constexpr std::size_t kRowWidth = 40;

//______________________________________________________________________________________
// Return the payloads of the rows at `row_addresses`, numbered by `cursor` at `place`, with `values` in the low bits.
std::vector<std::uint64_t> number_rows(const std::vector<std::uintptr_t>& row_addresses, RowNumberPlace place,
                                       RowNumberCursor& cursor, RowSegments& segments, std::uint64_t values) {
  std::vector<std::uint64_t> payloads{};
  payloads.reserve(row_addresses.size());
  for (const std::uintptr_t address : row_addresses) {
    payloads.push_back(values | place.encode(cursor.number_row(address, segments)));
  }
  return payloads;
}

//______________________________________________________________________________________
// Expect that `segments` gives the `row_addresses` back for `payloads`.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the payloads and the addresses that they must give.
void expect_addresses(const RowSegments& segments, RowNumberPlace place, const std::vector<std::uint64_t>& payloads,
                      const std::vector<std::uintptr_t>& row_addresses) {
  std::vector<std::uint64_t> addresses(payloads.size());
  segments.read_addresses(payloads, place, addresses);
  EXPECT_EQ(addresses, std::vector<std::uint64_t>(row_addresses.begin(), row_addresses.end()));
}

//______________________________________________________________________________________
// Return the addresses of `count` rows that follow each other from `first_address` on.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): an address and a count.
std::vector<std::uintptr_t> make_block(std::uintptr_t first_address, std::size_t count) {
  std::vector<std::uintptr_t> row_addresses{};
  row_addresses.reserve(count);
  for (const std::size_t row : std::views::iota(std::size_t{0}, count)) {
    row_addresses.push_back(first_address + (row * kRowWidth));
  }
  return row_addresses;
}

TEST(RowNumbers, TakesThePlaceOnlyIfTheNumbersOfAllRowsFit) {
  // 2^18 rows: at most 2^18 segments of 2^11 numbers, 29 bits.
  constexpr std::uint64_t kRows = std::uint64_t{1} << 18;
  EXPECT_TRUE(RowNumberPlace::try_create(64 - 18 - kRowPlaceBits, kRows).has_value());
  EXPECT_FALSE(RowNumberPlace::try_create(64 - 18 - kRowPlaceBits + 1, kRows).has_value());
  EXPECT_FALSE(RowNumberPlace::try_create(64 - 18 - kRowPlaceBits, kRows + 1).has_value());
  // One row or none: one segment at most.
  EXPECT_TRUE(RowNumberPlace::try_create(64 - kRowPlaceBits, 1).has_value());
  EXPECT_TRUE(RowNumberPlace::try_create(64 - kRowPlaceBits, 0).has_value());
  EXPECT_FALSE(RowNumberPlace::try_create(64 - kRowPlaceBits + 1, 1).has_value());
  EXPECT_FALSE(RowNumberPlace::try_create(64, 1).has_value());
  EXPECT_FALSE(RowNumberPlace::try_create(1, ~std::uint64_t{0}).has_value());
}

TEST(RowNumbers, HoldsTheLargestNumberOfTheBound) {
  constexpr std::uint64_t kRows = 1000;
  constexpr unsigned kValueBits = 64 - 10 - kRowPlaceBits;
  const std::optional<RowNumberPlace> place = RowNumberPlace::try_create(kValueBits, kRows);
  if (!place.has_value()) {
    FAIL() << "The numbers of these rows must fit above the values.";
  }
  const std::uint64_t largest_number = (kRows * kSegmentRowCount) - 1;
  ASSERT_TRUE(place->can_hold(largest_number));
  constexpr std::uint64_t kValues = (std::uint64_t{1} << kValueBits) - 1;
  EXPECT_EQ(place->decode(kValues | place->encode(largest_number)), largest_number);
  EXPECT_FALSE(place->can_hold(std::uint64_t{1} << (64 - kValueBits)));
}

TEST(RowNumbers, FindsRowsOfSeveralSegmentsAndBlocks) {
  const std::optional<RowNumberPlace> place = RowNumberPlace::try_create(20, 1'000'000);
  if (!place.has_value()) {
    FAIL() << "The numbers of these rows must fit above the values.";
  }
  RowSegments segments{kRowWidth};
  RowNumberCursor cursor{};
  // A block of more than two segments, a block elsewhere, and a row that continues the second block in a later call.
  std::vector<std::uintptr_t> row_addresses = make_block(std::uintptr_t{1} << 40, (2 * kSegmentRowCount) + 3);
  const std::vector<std::uintptr_t> second_block = make_block(std::uintptr_t{1} << 30, 5);
  row_addresses.insert(row_addresses.end(), second_block.begin(), second_block.end());
  std::vector<std::uint64_t> payloads = number_rows(row_addresses, *place, cursor, segments, 0xfffff);
  const std::vector<std::uintptr_t> later_rows = {second_block.back() + kRowWidth, 8};
  const std::vector<std::uint64_t> later_payloads = number_rows(later_rows, *place, cursor, segments, 0);
  payloads.insert(payloads.end(), later_payloads.begin(), later_payloads.end());
  row_addresses.insert(row_addresses.end(), later_rows.begin(), later_rows.end());
  expect_addresses(segments, *place, payloads, row_addresses);
  // The values below the numbers stay as they were.
  EXPECT_EQ(payloads.front() & 0xfffff, 0xfffffU);
}

TEST(RowNumbers, GivesEveryRowOfAllThreadsItsOwnNumber) {
  const std::optional<RowNumberPlace> place = RowNumberPlace::try_create(10, 1'000'000);
  if (!place.has_value()) {
    FAIL() << "The numbers of these rows must fit above the values.";
  }
  constexpr std::size_t kThreads = 4;
  constexpr std::size_t kRowsPerThread = 10'000;
  RowSegments segments{kRowWidth};
  const RowNumberPlace number_place = *place;
  std::vector<std::vector<std::uintptr_t>> row_addresses{};
  row_addresses.reserve(kThreads);
  for (const std::size_t thread : std::views::iota(std::size_t{0}, kThreads)) {
    row_addresses.push_back(make_block((thread + 1) * (std::uintptr_t{1} << 32), kRowsPerThread));
  }
  std::vector<std::vector<std::uint64_t>> payloads(kThreads);
  {
    std::vector<std::jthread> threads{};
    threads.reserve(kThreads);
    for (const auto& [thread_rows, thread_payloads] : std::views::zip(row_addresses, payloads)) {
      threads.emplace_back([&thread_rows, &thread_payloads, &segments, number_place] {
        RowNumberCursor cursor{};
        thread_payloads = number_rows(thread_rows, number_place, cursor, segments, 0);
      });
    }
  }
  std::vector<std::uint64_t> all_payloads{};
  for (const auto& [thread_rows, thread_payloads] : std::views::zip(row_addresses, payloads)) {
    expect_addresses(segments, *place, thread_payloads, thread_rows);
    all_payloads.insert(all_payloads.end(), thread_payloads.begin(), thread_payloads.end());
  }
  std::ranges::sort(all_payloads);
  EXPECT_EQ(std::ranges::adjacent_find(all_payloads), all_payloads.end());
}

TEST(RowNumbers, NeedsNoMoreSegmentsThanRowsIfNoRowFollowsAnother) {
  // The worst case for the bound: every row opens a segment of its own, in two threads' cursors.
  constexpr std::uint64_t kRows = 64;
  const std::optional<RowNumberPlace> place = RowNumberPlace::try_create(64 - 6 - kRowPlaceBits, kRows);
  if (!place.has_value()) {
    FAIL() << "The numbers of these rows must fit above the values.";
  }
  const RowNumberPlace number_place = *place;
  RowSegments segments{kRowWidth};
  std::array<RowNumberCursor, 2> cursors{};
  for (const std::uint64_t row : std::views::iota(std::uint64_t{0}, kRows)) {
    // The rows lie two row widths apart, so none follows another in memory.
    const std::uint64_t row_number =
        cursors.at(row % 2).number_row(std::uintptr_t{4096} + (row * 4 * kRowWidth), segments);
    EXPECT_EQ(row_number, row * kSegmentRowCount);
    EXPECT_TRUE(number_place.can_hold(row_number));
  }
}

}  // namespace
