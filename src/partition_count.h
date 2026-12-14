#ifndef DSE_PARTITION_COUNT_H
#define DSE_PARTITION_COUNT_H

#include <algorithm>  // std::clamp
#include <bit>        // std::bit_ceil, std::countr_zero
#include <cstddef>    // std::size_t

#include "key_hash.h"  // dse::KeyHash

namespace dse {

// Represents the number of hash partitions of a build side: a power of two from 1 to 65'536.
//
// The highest bits of a hash select the partition, and the highest bits select the directory slot as well. With a power
// of two, every partition therefore covers one contiguous range of slots, which one thread can build alone
// (Birler et al., Section 3.3).
class PartitionCount {
 private:
  static constexpr std::size_t kLargestCount = std::size_t{1} << 16U;  // Far below the `2^32` slots of a directory.

  unsigned partition_bit_count_;  // `log2` of the partition count, 0 to 16.

  //______________________________________________________________________________________
  // Return `log2` of the partition count.
  [[nodiscard]] unsigned read_bit_count() const { return partition_bit_count_; }

  //______________________________________________________________________________________
  // Store `log2` of the partition count. Private, so that only `round_up` chooses the value.
  explicit PartitionCount(unsigned partition_bit_count) : partition_bit_count_{partition_bit_count} {}

 public:
  //______________________________________________________________________________________
  // Return the smallest legal partition count that is at least `requested_count`; 65'536 for a larger request.
  [[nodiscard]] static PartitionCount round_up(std::size_t requested_count) {
    const std::size_t legal_count = std::bit_ceil(std::clamp(requested_count, std::size_t{1}, kLargestCount));
    return PartitionCount{static_cast<unsigned>(std::countr_zero(legal_count))};
  }

  //______________________________________________________________________________________
  // Return the number of partitions.
  [[nodiscard]] std::size_t get_count() const { return std::size_t{1} << read_bit_count(); }

  //______________________________________________________________________________________
  // Return the partition of `hash`, its highest bits (Figure 9, line 5).
  [[nodiscard]] std::size_t get_partition_index(KeyHash hash) const {
    // Two shifts, because a single shift by 64 is undefined for a partition count of 1.
    return (hash.bits >> 1U) >> (63U - read_bit_count());
  }
};

}  // namespace dse

#endif  // DSE_PARTITION_COUNT_H
