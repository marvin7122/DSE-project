#include "row_numbers.h"

#include <algorithm>  // std::ranges::transform
#include <bit>        // std::bit_width
#include <cassert>    // assert

namespace dse {

namespace {

constexpr unsigned kPayloadBits = 64;

}  // namespace

//______________________________________________________________________________________________________________________
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): bits and rows, each named after what it counts at the calls.
std::optional<RowNumberPlace> RowNumberPlace::try_create(unsigned value_bit_count, std::uint64_t largest_row_count) {
  // The bits of the largest number of a segment; without rows there is no number at all.
  const auto segment_bits =
      static_cast<unsigned>(std::bit_width(largest_row_count == 0 ? std::uint64_t{0} : largest_row_count - 1));
  if (value_bit_count >= kPayloadBits || segment_bits + kRowPlaceBits > kPayloadBits - value_bit_count) {
    return std::nullopt;
  }
  return RowNumberPlace{value_bit_count};
}

//______________________________________________________________________________________________________________________
bool RowNumberPlace::can_hold(std::uint64_t row_number) const {
  // Two shifts, because a shift by 64 is not defined, and `value_bit_count_` can be 0.
  return value_bit_count_ == 0 || (row_number >> (kPayloadBits - value_bit_count_)) == 0;
}

//______________________________________________________________________________________________________________________
std::uint64_t RowNumberPlace::encode(std::uint64_t row_number) const {
  assert(can_hold(row_number) && "The row number does not fit above the packed values.");
  return row_number << value_bit_count_;
}

//______________________________________________________________________________________________________________________
RowSegments::RowSegments(std::size_t row_width) : row_width_{row_width} {
  assert(row_width > 0 && "Rows without bytes have no addresses of their own.");
}

//______________________________________________________________________________________________________________________
std::uint64_t RowSegments::add_segment(std::uintptr_t first_address) {
  const std::scoped_lock lock{mutex_};
  first_addresses_.push_back(first_address);
  return (first_addresses_.size() - 1) * kSegmentRowCount;
}

//______________________________________________________________________________________________________________________
void RowSegments::read_addresses(std::span<const std::uint64_t> payloads, RowNumberPlace place,
                                 std::span<std::uint64_t> addresses) const {
  assert(payloads.size() == addresses.size() && "Every payload needs one place for its address.");
  // Local copies, so that the compiler need not expect that a written address changes them.
  const std::span<const std::uintptr_t> first_addresses{first_addresses_};
  const std::size_t row_width = row_width_;
  std::ranges::transform(payloads, addresses.begin(), [first_addresses, row_width, place](std::uint64_t payload) {
    const std::uint64_t row_number = place.decode(payload);
    assert((row_number >> kRowPlaceBits) < first_addresses.size() && "The payload names a segment that was not added.");
    return first_addresses[row_number >> kRowPlaceBits] + ((row_number & (kSegmentRowCount - 1)) * row_width);
  });
}

//______________________________________________________________________________________________________________________
std::uint64_t RowNumberCursor::number_row(std::uintptr_t address, RowSegments& segments) {
  if (free_count_ == 0 || address != next_address_) {
    next_number_ = segments.add_segment(address);
    free_count_ = kSegmentRowCount;
  }
  next_address_ = address + segments.get_row_width();
  --free_count_;
  return next_number_++;
}

}  // namespace dse
