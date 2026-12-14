#include "partition_count.h"

#include <gtest/gtest.h>  // TEST

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <limits>   // std::numeric_limits

namespace {

using dse::KeyHash;
using dse::PartitionCount;

//______________________________________________________________________________________
// Intent: every request yields a power of two in the legal range, at least as large as the request where possible.
TEST(PartitionCount, roundsEveryRequestToALegalCount) {
  EXPECT_EQ(PartitionCount::round_up(0).get_count(), 1);
  EXPECT_EQ(PartitionCount::round_up(1).get_count(), 1);
  EXPECT_EQ(PartitionCount::round_up(5).get_count(), 8);
  EXPECT_EQ(PartitionCount::round_up(64).get_count(), 64);
  EXPECT_EQ(PartitionCount::round_up(std::numeric_limits<std::size_t>::max()).get_count(), 65'536);
}

//______________________________________________________________________________________
// Intent: the highest hash bits select the partition, also for one partition, where no bit is left.
TEST(PartitionCount, selectsPartitionByHighestHashBits) {
  constexpr KeyHash kHighestHash{std::numeric_limits<std::uint64_t>::max()};
  EXPECT_EQ(PartitionCount::round_up(1).get_partition_index(kHighestHash), 0);
  EXPECT_EQ(PartitionCount::round_up(8).get_partition_index(kHighestHash), 7);
  EXPECT_EQ(PartitionCount::round_up(8).get_partition_index(KeyHash{std::uint64_t{0b011} << 61U}), 3);
}

}  // namespace
