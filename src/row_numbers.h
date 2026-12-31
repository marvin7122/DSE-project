#ifndef DSE_ROW_NUMBERS_H
#define DSE_ROW_NUMBERS_H

#include <cstddef>   // std::size_t
#include <cstdint>   // std::uint64_t, std::uintptr_t
#include <mutex>     // std::mutex
#include <optional>  // std::optional
#include <span>      // std::span
#include <vector>    // std::vector

// Optimization E125: a build tuple names its stored row by a number of few bits, so that packed build values fit beside
// it in one payload, and the output reads these values from the tuple instead of the row.
// Source: research/experiments/112-fresh-profile/ (most of the misses are on stored rows).
// Evidence: research/experiments/125-integers-beside-text/.

namespace dse {

// The bits of a row number that say which row of a segment it is.
inline constexpr unsigned kRowPlaceBits = 11;

// The most rows of a segment.
inline constexpr std::uint64_t kSegmentRowCount = std::uint64_t{1} << kRowPlaceBits;

// Represents where the number of a row is in a payload: above the bits of packed values. A row number is the number of
// a segment times `kSegmentRowCount` plus the place of the row in the segment.
class RowNumberPlace {
 private:
  unsigned value_bit_count_;  // The bits below the row number, less than 64 - `kRowPlaceBits` + 1.

  //______________________________________________________________________________________
  // Construct the place above `value_bit_count` bits.
  explicit RowNumberPlace(unsigned value_bit_count) : value_bit_count_{value_bit_count} {}

 public:
  //______________________________________________________________________________________
  // Return the place above `value_bit_count` bits for a build side of at most `largest_row_count` rows, or nothing if
  // the bits above do not hold the numbers of so many rows. A segment holds at least one row, so there are at most as
  // many segments as rows, and every number is below `largest_row_count * kSegmentRowCount`.
  [[nodiscard]] static std::optional<RowNumberPlace> try_create(unsigned value_bit_count,
                                                                std::uint64_t largest_row_count);

  //______________________________________________________________________________________
  // Return the number of bits below the row number.
  [[nodiscard]] unsigned get_value_bit_count() const { return value_bit_count_; }

  //______________________________________________________________________________________
  // Return whether the bits above the values hold `row_number`.
  [[nodiscard]] bool can_hold(std::uint64_t row_number) const;

  //______________________________________________________________________________________
  // Return the bits of a payload that stand for `row_number`. Requires: `can_hold(row_number)`.
  [[nodiscard]] std::uint64_t encode(std::uint64_t row_number) const;

  //______________________________________________________________________________________
  // Return the row number in `payload`.
  [[nodiscard]] std::uint64_t decode(std::uint64_t payload) const { return payload >> value_bit_count_; }
};

// Represents where the segments of rows of all threads are. Threads add segments at the same time; the addresses are
// read only after the last segment was added.
class RowSegments {
 private:
  std::mutex mutex_{};                             // Protects `first_addresses_` while segments are added.
  std::vector<std::uintptr_t> first_addresses_{};  // Element `s` = the address of the first row of segment `s`.
  std::size_t row_width_;                          // The distance of two rows of a segment in bytes, at least 1.

 public:
  //______________________________________________________________________________________
  // Construct the list without segments for rows that are `row_width` bytes wide. Requires: `row_width > 0`.
  explicit RowSegments(std::size_t row_width);

  [[nodiscard]] std::size_t get_row_width() const { return row_width_; }

  //______________________________________________________________________________________
  // Add the segment whose first row is at `first_address` and return the number of this row.
  [[nodiscard]] std::uint64_t add_segment(std::uintptr_t first_address);

  //______________________________________________________________________________________
  // Write to `addresses[i]` the address of the row whose number `payloads[i]` holds at `place`. Requires: both lists
  // have the same size, the numbers are the ones of rows of these segments, and no thread adds a segment.
  void read_addresses(std::span<const std::uint64_t> payloads, RowNumberPlace place,
                      std::span<std::uint64_t> addresses) const;
};

// Represents the numbering of the rows that one thread stores: the segment that it fills.
class RowNumberCursor {
 private:
  std::uint64_t next_number_{0};    // The number of the next row, if it follows the last one.
  std::uint64_t free_count_{0};     // How many more rows the segment takes; 0 before the first segment.
  std::uintptr_t next_address_{0};  // The address that a row must have to follow the last one.

 public:
  //______________________________________________________________________________________
  // Return the number of the row at `address`. It goes into the current segment if it follows the last row in memory
  // and the segment has a place, and else into a new segment of `segments`.
  [[nodiscard]] std::uint64_t number_row(std::uintptr_t address, RowSegments& segments);
};

}  // namespace dse

#endif  // DSE_ROW_NUMBERS_H
