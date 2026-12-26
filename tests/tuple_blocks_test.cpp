#include "tuple_blocks.h"

#include <gtest/gtest.h>  // TEST

#include <bit>      // std::bit_cast
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t, std::uintptr_t
#include <span>     // std::span
#include <utility>  // std::move
#include <vector>   // std::vector

#include "join_tuple.h"  // dse::JoinKey, dse::SizedBuildTuple

namespace {

using dse::JoinKey;
using dse::TupleBlock;
using dse::TupleBlocks;
using Tuple = dse::SizedBuildTuple<32>;

constexpr std::size_t kChunkTuples = 2048;
constexpr std::size_t kHugePageBytes = std::size_t{2} << 20U;

//______________________________________________________________________________________
// Write tuples with the keys `first_key`, `first_key + 1`, ... into `tuples`.
void write_keys(std::span<Tuple> tuples, std::uint64_t first_key) {
  for (Tuple& tuple : tuples) {
    tuple = Tuple{.key = JoinKey{first_key}};
    ++first_key;
  }
}

//______________________________________________________________________________________
// Append `chunk_count` chunks of `kChunkTuples` tuples with the keys 0, 1, ... to `blocks`.
void append_chunks(TupleBlocks<Tuple>& blocks, std::size_t chunk_count) {
  std::uint64_t next_key = 0;
  for (std::size_t chunk = 0; chunk < chunk_count; ++chunk) {
    write_keys(blocks.append(kChunkTuples).tuples, next_key);
    next_key += kChunkTuples;
  }
}

//______________________________________________________________________________________
// Append chunks of `kChunkTuples` tuples until the block of one huge page, which holds one chunk already, is full, and
// expect each of them in block `block_index`.
void fill_large_block(TupleBlocks<Tuple>& blocks, std::size_t block_index) {
  for (std::size_t chunk = 1; chunk < TupleBlocks<Tuple>::kLargeBlockTuples / kChunkTuples; ++chunk) {
    const TupleBlocks<Tuple>::AppendedTuples appended = blocks.append(kChunkTuples);
    write_keys(appended.tuples, 0);
    EXPECT_EQ(appended.block_index, block_index);
  }
}

//______________________________________________________________________________________
// Expect that the `ranges` are neither empty nor too large and hold the keys 0, 1, ... in order, and return the number
// of their tuples.
std::uint64_t expect_consecutive_keys(std::span<const std::span<const Tuple>> ranges) {
  std::uint64_t expected_key = 0;
  for (const std::span<const Tuple> range : ranges) {
    EXPECT_LE(range.size(), dse::kTuplesPerRange);
    EXPECT_FALSE(range.empty());
    for (const Tuple& tuple : range) {
      EXPECT_EQ(tuple.key, JoinKey{expected_key});
      ++expected_key;
    }
  }
  return expected_key;
}

//______________________________________________________________________________________
// Intent: a block fills up to its capacity, and a move hands over the tuples at the same address.
TEST(TupleBlock, fillsUpAndMovesItsTuples) {
  TupleBlock<Tuple> block{4};
  write_keys(block.append(3), 0);
  write_keys(block.append(1), 3);
  EXPECT_EQ(block.get_free_count(), 0);
  const Tuple* const address = block.get_tuples().data();

  TupleBlock<Tuple> moved_block{std::move(block)};
  EXPECT_EQ(moved_block.get_tuples().data(), address);
  ASSERT_EQ(moved_block.get_tuples().size(), 4);
  EXPECT_EQ(moved_block.get_tuples().back().key, JoinKey{3});
  EXPECT_TRUE(block.get_tuples().empty());  // NOLINT(bugprone-use-after-move): the state after the move is specified.

  block = std::move(moved_block);
  EXPECT_EQ(block.get_tuples().data(), address);
  EXPECT_EQ(block.get_tuples().size(), 4);
}

//______________________________________________________________________________________
// Intent: the blocks have room for 1 MiB before the first block of one huge page, which starts at a huge page.
TEST(TupleBlocks, changesFromSmallToLargeBlocks) {
  constexpr std::size_t kSmallBlockCount = TupleBlocks<Tuple>::kTuplesInSmallBlocks / 4096;
  TupleBlocks<Tuple> blocks{};
  append_chunks(blocks, 2 * kSmallBlockCount);
  EXPECT_EQ(blocks.get_block_count(), kSmallBlockCount);

  const TupleBlocks<Tuple>::AppendedTuples first_large = blocks.append(kChunkTuples);
  write_keys(first_large.tuples, 0);
  EXPECT_EQ(first_large.block_index, kSmallBlockCount);
  EXPECT_EQ(first_large.first_tuple_index, 0);
  EXPECT_EQ(std::bit_cast<std::uintptr_t>(first_large.tuples.data()) % kHugePageBytes, 0);
  // The large block takes all further tuples of its huge page.
  fill_large_block(blocks, kSmallBlockCount);
  EXPECT_EQ(blocks.append(1).block_index, kSmallBlockCount + 1);
}

//______________________________________________________________________________________
// Intent: the ranges hold every tuple once, in order, and none is larger than the work of one thread.
TEST(TupleBlocks, splitsAllTuplesIntoRanges) {
  constexpr std::size_t kChunkCount = 100;
  TupleBlocks<Tuple> blocks{};
  append_chunks(blocks, kChunkCount);
  EXPECT_EQ(blocks.count_tuples(), kChunkCount * kChunkTuples);

  const std::vector<std::span<const Tuple>> ranges = blocks.get_ranges();
  EXPECT_EQ(expect_consecutive_keys(ranges), kChunkCount * kChunkTuples);
}

//______________________________________________________________________________________
// Intent: blocks of another list go behind the own ones, and released blocks hold no tuples.
TEST(TupleBlocks, takesAndReleasesBlocks) {
  TupleBlocks<Tuple> blocks{};
  append_chunks(blocks, 1);
  TupleBlocks<Tuple> other_blocks{};
  append_chunks(other_blocks, 40);
  const std::size_t other_block_count = other_blocks.get_block_count();

  blocks.take_blocks_of(other_blocks);
  EXPECT_EQ(other_blocks.get_block_count(), 0);
  EXPECT_EQ(blocks.get_block_count(), 1 + other_block_count);
  EXPECT_EQ(blocks.count_tuples(), 41 * kChunkTuples);
  EXPECT_EQ(blocks.get_blocks().at(1).size(), 2 * kChunkTuples);

  for (std::size_t block_index = 0; block_index < blocks.get_block_count(); ++block_index) {
    blocks.release_block(block_index);
  }
  EXPECT_EQ(blocks.count_tuples(), 0);
}

}  // namespace
