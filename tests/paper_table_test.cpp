#include <gtest/gtest.h>  // TEST, EXPECT_EQ, EXPECT_THAT

#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t
#include <random>   // std::mt19937_64
#include <ranges>   // std::views::iota
#include <vector>   // std::vector

#include "partitioned_build_side.h"  // dse::PaperPartitionedBuildSide
#include "unchained_hash_table.h"
#include "worker_team.h"  // dse::WorkerTeam

namespace {

using dse::BuildTuple;
using dse::JoinKey;
using dse::PaperPartitionedBuildSide;
using dse::PaperUnchainedHashTable;
using dse::Payload;
using dse::UnchainedHashTable;
using dse::WorkerTeam;

// Represents the parameters of `generate_tuples`, so that the two counts cannot be swapped at a call site.
struct TupleGenerationParameters {
  std::size_t tuple_count{};           // The number of tuples to generate.
  std::uint64_t distinct_key_count{};  // Every generated key lies below this count.
};

//______________________________________________________________________________________
// Return random tuples whose keys lie below `parameters.distinct_key_count`; the payload is the row number.
std::vector<BuildTuple> generate_tuples(TupleGenerationParameters parameters) {
  std::vector<BuildTuple> build_tuples(parameters.tuple_count);
  std::mt19937_64 random_generator{7};  // Fixed seed, so that a failure can be reproduced.
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, parameters.tuple_count)) {
    build_tuples[row_number] =
        BuildTuple{.key = JoinKey{random_generator() % parameters.distinct_key_count}, .payload = Payload{row_number}};
  }
  return build_tuples;
}

}  // namespace

//______________________________________________________________________________________
// Intent: the paper variant finds the same matches as the optimized table, for present and absent keys alike,
// including duplicates. This proves that stored hashes and 4 KiB chunks change no result.
TEST(PaperUnchainedHashTable, matchesOptimizedTable) {
  const std::vector<BuildTuple> build_tuples = generate_tuples({.tuple_count = 10'000, .distinct_key_count = 3'000});
  const PaperUnchainedHashTable paper_table{build_tuples};
  const UnchainedHashTable optimized_table{build_tuples};
  for (const std::uint64_t raw_key : std::views::iota(std::uint64_t{0}, std::uint64_t{4'000})) {
    const JoinKey key{raw_key};
    EXPECT_EQ(paper_table.count_matches(key), optimized_table.count_matches(key));
    EXPECT_EQ(paper_table.lookup(key), optimized_table.lookup(key));
  }
}

//______________________________________________________________________________________
// Intent: an empty paper table finds nothing, and a batched probe of no keys returns no counts.
TEST(PaperUnchainedHashTable, emptyTableAndEmptyBatch) {
  const PaperUnchainedHashTable paper_table{std::vector<BuildTuple>{}};
  EXPECT_EQ(paper_table.count_matches(JoinKey{42}), 0);
  EXPECT_TRUE(paper_table.count_matches_batched({}).empty());
}

//______________________________________________________________________________________
// Intent: the parallel paper build (paper collection, four workers) finds the same matches as the sequential one.
TEST(PaperUnchainedHashTable, parallelBuildMatchesSequentialBuild) {
  const std::vector<BuildTuple> build_tuples = generate_tuples({.tuple_count = 50'000, .distinct_key_count = 5'000});
  const PaperUnchainedHashTable sequential_table{build_tuples};
  WorkerTeam team{4};
  const PaperPartitionedBuildSide build_side{build_tuples, dse::PartitionCount::round_up(256), team};
  const PaperUnchainedHashTable parallel_table{build_side, team};
  for (const std::uint64_t raw_key : std::views::iota(std::uint64_t{0}, std::uint64_t{6'000})) {
    EXPECT_EQ(parallel_table.count_matches(JoinKey{raw_key}), sequential_table.count_matches(JoinKey{raw_key}));
  }
}

//______________________________________________________________________________________
// Intent: the pipelined batched probe returns the same counts as one probe per key, in input order, for hits,
// misses and duplicates alike.
TEST(PaperUnchainedHashTable, batchedProbeMatchesSingleProbes) {
  const std::vector<BuildTuple> build_tuples = generate_tuples({.tuple_count = 10'000, .distinct_key_count = 3'000});
  const PaperUnchainedHashTable paper_table{build_tuples};
  const UnchainedHashTable optimized_table{build_tuples};

  std::vector<JoinKey> probe_keys{};
  std::mt19937_64 random_generator{11};  // Fixed seed, so that a failure can be reproduced.
  for ([[maybe_unused]] const std::size_t key_index : std::views::iota(std::size_t{0}, std::size_t{5'000})) {
    probe_keys.push_back(JoinKey{random_generator() % 4'000});
  }

  const std::vector<std::size_t> paper_counts = paper_table.count_matches_batched(probe_keys);
  const std::vector<std::size_t> optimized_counts = optimized_table.count_matches_batched(probe_keys);
  ASSERT_EQ(paper_counts.size(), probe_keys.size());
  for (const std::size_t key_index : std::views::iota(std::size_t{0}, probe_keys.size())) {
    EXPECT_EQ(paper_counts[key_index], paper_table.count_matches(probe_keys[key_index]));
    EXPECT_EQ(optimized_counts[key_index], paper_counts[key_index]);
  }
}
