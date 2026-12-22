#include "hash_join.h"

#include <gtest/gtest.h>  // TEST, EXPECT_EQ, EXPECT_TRUE

#include <algorithm>  // std::ranges::equal_range, std::ranges::sort
#include <array>      // std::array
#include <cstddef>    // std::size_t
#include <ranges>     // std::views::iota
#include <span>       // std::span
#include <utility>    // std::move
#include <vector>     // std::vector

#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinedTuple, dse::JoinKey, dse::Payload, dse::ProbeTuple
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "worker_team.h"            // dse::WorkerTeam
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_tuples

namespace {

using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinedTuple;
using dse::JoinKey;
using dse::Payload;
using dse::ProbeTuple;
using dse::RobinHoodHashTable;
using dse::UnchainedHashTable;
using dse::WorkerTeam;

// The join concept must accept all three tables of the project; a table that stops satisfying the concept fails
// this file at compile time instead of failing a join call site elsewhere.
static_assert(dse::JoinBuildTable<UnchainedHashTable>, "The unchained table must stay usable as a join build side.");
static_assert(dse::JoinBuildTable<ChainedHashTable>, "The chained table must stay usable as a join build side.");
static_assert(dse::JoinBuildTable<RobinHoodHashTable>, "The Robin Hood table must stay usable as a join build side.");

//______________________________________________________________________________________
// Return whether `left_joined_tuple` sorts before `right_joined_tuple` by build payload, then by probe payload,
// so that two join outputs can be compared as multisets.
bool joined_tuple_is_before(const JoinedTuple& left_joined_tuple, const JoinedTuple& right_joined_tuple) {
  if (left_joined_tuple.build_payload.bits != right_joined_tuple.build_payload.bits) {
    return left_joined_tuple.build_payload.bits < right_joined_tuple.build_payload.bits;
  }
  return left_joined_tuple.probe_payload.bits < right_joined_tuple.probe_payload.bits;
}

//______________________________________________________________________________________
// Sort `joined_tuples` by both payloads and return the sorted vector, so that join outputs with unspecified
// match order compare by their multiset of payload pairs.
std::vector<JoinedTuple> sort_joined_tuples(std::vector<JoinedTuple> joined_tuples) {
  std::ranges::sort(joined_tuples, joined_tuple_is_before);
  return joined_tuples;
}

//______________________________________________________________________________________
// Sort `payloads` by payload value and return the sorted vector, so that payload outputs compare as multisets.
std::vector<Payload> sort_payloads(std::vector<Payload> payloads) {
  std::ranges::sort(payloads, {}, &Payload::bits);
  return payloads;
}

//______________________________________________________________________________________
// Return a copy of `build_tuples` sorted by key, so that the reference join finds the build tuples of one key as
// one equal range. The reference join is a sort-based join: it shares no code with the hash join under test.
std::vector<BuildTuple> sort_build_tuples_by_key(std::span<const BuildTuple> build_tuples) {
  std::vector<BuildTuple> sorted_build_tuples{build_tuples.begin(), build_tuples.end()};
  std::ranges::sort(sorted_build_tuples, {}, [](const BuildTuple& build_tuple) { return build_tuple.key.bits; });
  return sorted_build_tuples;
}

//______________________________________________________________________________________
// Return the build tuples of `sorted_build_tuples` whose key equals `probe_key`, as one equal range.
// Requires: `sorted_build_tuples` is sorted by key, as `sort_build_tuples_by_key` returns the tuples.
auto find_reference_matches(const std::vector<BuildTuple>& sorted_build_tuples, JoinKey probe_key) {
  return std::ranges::equal_range(sorted_build_tuples, probe_key.bits, {},
                                  [](const BuildTuple& build_tuple) { return build_tuple.key.bits; });
}

//______________________________________________________________________________________
// Return the joined tuples of a sort-based inner join of `build_tuples` and `probe_tuples`: one payload pair per
// pair of tuples with the same key. This reference join is the oracle of the hash join tests.
std::vector<JoinedTuple> reference_hash_join(std::span<const BuildTuple> build_tuples,
                                             std::span<const ProbeTuple> probe_tuples) {
  const std::vector<BuildTuple> sorted_build_tuples = sort_build_tuples_by_key(build_tuples);
  // `reference_joined_tuples` holds one payload pair per matching pair found so far, in probe order.
  std::vector<JoinedTuple> reference_joined_tuples{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    for (const BuildTuple& matching_build_tuple : find_reference_matches(sorted_build_tuples, probe_tuple.key)) {
      reference_joined_tuples.push_back(
          JoinedTuple{.build_payload = matching_build_tuple.payload, .probe_payload = probe_tuple.payload});
    }
  }
  return reference_joined_tuples;
}

//______________________________________________________________________________________
// Return the probe payloads of a sort-based semi join of `build_tuples` and `probe_tuples`: the payload of every
// probe tuple whose key occurs in `build_tuples`, in probe order.
std::vector<Payload> reference_semi_join(std::span<const BuildTuple> build_tuples,
                                         std::span<const ProbeTuple> probe_tuples) {
  const std::vector<BuildTuple> sorted_build_tuples = sort_build_tuples_by_key(build_tuples);
  // `matching_probe_payloads` holds the payload of every probe tuple with a match so far, in probe order.
  std::vector<Payload> matching_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    if (!find_reference_matches(sorted_build_tuples, probe_tuple.key).empty()) {
      matching_probe_payloads.push_back(probe_tuple.payload);
    }
  }
  return matching_probe_payloads;
}

//______________________________________________________________________________________
// Return the probe payloads of a sort-based anti join of `build_tuples` and `probe_tuples`: the payload of every
// probe tuple whose key occurs in no build tuple, in probe order.
std::vector<Payload> reference_anti_join(std::span<const BuildTuple> build_tuples,
                                         std::span<const ProbeTuple> probe_tuples) {
  const std::vector<BuildTuple> sorted_build_tuples = sort_build_tuples_by_key(build_tuples);
  // `unmatched_probe_payloads` holds the payload of every probe tuple without a match so far, in probe order.
  std::vector<Payload> unmatched_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    if (find_reference_matches(sorted_build_tuples, probe_tuple.key).empty()) {
      unmatched_probe_payloads.push_back(probe_tuple.payload);
    }
  }
  return unmatched_probe_payloads;
}

//______________________________________________________________________________________
// Expect the inner, semi and anti join over a `Table` built from `build_tuples` to return the same tuples and
// payloads as the sort-based reference joins over the same tuples, for the probe tuples `probe_tuples`. The
// payloads are row numbers in every caller, so equal payload pairs prove that the same rows matched.
template <typename Table>
void expect_joins_match_reference(std::span<const BuildTuple> build_tuples, std::span<const ProbeTuple> probe_tuples) {
  const Table table{build_tuples};
  EXPECT_EQ(sort_joined_tuples(dse::hash_join(table, probe_tuples)),
            sort_joined_tuples(reference_hash_join(build_tuples, probe_tuples)));
  // Semi and anti join preserve probe order, so their outputs compare without sorting.
  EXPECT_EQ(dse::semi_join(table, probe_tuples), reference_semi_join(build_tuples, probe_tuples));
  EXPECT_EQ(dse::anti_join(table, probe_tuples), reference_anti_join(build_tuples, probe_tuples));
}

//______________________________________________________________________________________
// Expect the joins over each of the three tables to match the reference joins for the same tuples, so that one
// call covers all three tables with one workload.
void expect_all_tables_match_reference(std::span<const BuildTuple> build_tuples,
                                       std::span<const ProbeTuple> probe_tuples) {
  expect_joins_match_reference<UnchainedHashTable>(build_tuples, probe_tuples);
  expect_joins_match_reference<ChainedHashTable>(build_tuples, probe_tuples);
  expect_joins_match_reference<RobinHoodHashTable>(build_tuples, probe_tuples);
}

//______________________________________________________________________________________
// Expect the semi and anti join over a `Table` built from `build_tuples` to partition the probe payloads of
// `probe_tuples`: every probe payload occurs in exactly one of the two outputs.
template <typename Table>
void expect_semi_and_anti_join_partition_probes(std::span<const BuildTuple> build_tuples,
                                                std::span<const ProbeTuple> probe_tuples) {
  const Table table{build_tuples};
  std::vector<Payload> partitioned_probe_payloads = dse::semi_join(table, probe_tuples);
  const std::vector<Payload> unmatched_probe_payloads = dse::anti_join(table, probe_tuples);
  partitioned_probe_payloads.insert(partitioned_probe_payloads.end(), unmatched_probe_payloads.begin(),
                                    unmatched_probe_payloads.end());

  // `all_probe_payloads` holds the payload of every probe tuple, in probe order.
  std::vector<Payload> all_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    all_probe_payloads.push_back(probe_tuple.payload);
  }
  EXPECT_EQ(sort_payloads(partitioned_probe_payloads), sort_payloads(all_probe_payloads));
}

// The build side with duplicates of keys 10 and 20, and the probe side with duplicates of key 10 and one probe
// key (40) without a match. Payloads are row numbers offset per side, so that every expected pair names its rows.
constexpr std::array<BuildTuple, 6> kDuplicateBuildTuples{
    BuildTuple{.key = JoinKey{10}, .payload = Payload{0}}, BuildTuple{.key = JoinKey{20}, .payload = Payload{1}},
    BuildTuple{.key = JoinKey{10}, .payload = Payload{2}}, BuildTuple{.key = JoinKey{30}, .payload = Payload{3}},
    BuildTuple{.key = JoinKey{20}, .payload = Payload{4}}, BuildTuple{.key = JoinKey{10}, .payload = Payload{5}}};
constexpr std::array<ProbeTuple, 5> kDuplicateProbeTuples{
    ProbeTuple{.key = JoinKey{20}, .payload = Payload{100}}, ProbeTuple{.key = JoinKey{10}, .payload = Payload{101}},
    ProbeTuple{.key = JoinKey{40}, .payload = Payload{102}}, ProbeTuple{.key = JoinKey{10}, .payload = Payload{103}},
    ProbeTuple{.key = JoinKey{30}, .payload = Payload{104}}};

}  // namespace

//______________________________________________________________________________________
// Intent: with duplicates on both sides, every table's joins produce exactly the payload pairs and payloads of
// the sort-based reference joins, including the probe tuple without a match.
TEST(HashJoin, duplicatesOnBothSidesMatchReference) {
  expect_all_tables_match_reference(kDuplicateBuildTuples, kDuplicateProbeTuples);
}

//______________________________________________________________________________________
// Intent: an empty build side matches no probe tuple in any table: the inner join is empty, and the anti join
// keeps every probe payload.
TEST(HashJoin, emptyBuildSideMatchesReference) {
  const std::vector<BuildTuple> empty_build_tuples{};
  expect_all_tables_match_reference(empty_build_tuples, kDuplicateProbeTuples);
}

//______________________________________________________________________________________
// Intent: an empty probe side produces empty output from all three joins over every table.
TEST(HashJoin, emptyProbeSideMatchesReference) {
  const std::vector<ProbeTuple> empty_probe_tuples{};
  expect_all_tables_match_reference(kDuplicateBuildTuples, empty_probe_tuples);
}

//______________________________________________________________________________________
// Intent: probe keys that occur in no build tuple produce no joined tuples and no semi-join payloads, and the
// anti join keeps all of the probe payloads, over every table.
TEST(HashJoin, noHitsMatchReference) {
  const std::vector<ProbeTuple> missing_probe_tuples{ProbeTuple{.key = JoinKey{40}, .payload = Payload{200}},
                                                     ProbeTuple{.key = JoinKey{50}, .payload = Payload{201}}};
  expect_all_tables_match_reference(kDuplicateBuildTuples, missing_probe_tuples);
  const UnchainedHashTable table{kDuplicateBuildTuples};
  EXPECT_TRUE(dse::hash_join(table, missing_probe_tuples).empty());
  EXPECT_TRUE(dse::semi_join(table, missing_probe_tuples).empty());
  EXPECT_EQ(dse::anti_join(table, missing_probe_tuples).size(), missing_probe_tuples.size());
}

//______________________________________________________________________________________
// Intent: the semi join and the anti join together contain every probe payload exactly once, over every table,
// also when probe payloads repeat nowhere and matches are mixed with misses.
TEST(HashJoin, semiAndAntiJoinPartitionProbePayloads) {
  expect_semi_and_anti_join_partition_probes<UnchainedHashTable>(kDuplicateBuildTuples, kDuplicateProbeTuples);
  expect_semi_and_anti_join_partition_probes<ChainedHashTable>(kDuplicateBuildTuples, kDuplicateProbeTuples);
  expect_semi_and_anti_join_partition_probes<RobinHoodHashTable>(kDuplicateBuildTuples, kDuplicateProbeTuples);
}

//______________________________________________________________________________________
// Intent: on a generated workload with eight build tuples per key and half of the probes hitting, every table's
// joins match the reference joins pair by pair, so payload correctness holds beyond hand-written tuples, and
// `generate_probe_tuples` pairs every generated probe key with its row number.
TEST(HashJoin, generatedWorkloadMatchesReference) {
  constexpr std::size_t kTupleCount = 7'200;
  constexpr std::size_t kMultiplicity = 8;
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kTupleCount, .multiplicity = kMultiplicity, .seed = 3});
  const std::vector<ProbeTuple> probe_tuples = dse::generate_probe_tuples(
      {.distinct_build_key_count = kTupleCount / kMultiplicity, .probe_count = 2'000, .hit_fraction = 0.5, .seed = 4});
  expect_all_tables_match_reference(build_tuples, probe_tuples);
}

//______________________________________________________________________________________
// Intent: every table's joins match the reference joins when long runs of probe tuples with and without matches
// alternate, so that the join over the unchained table switches between its two probes in both directions.
TEST(HashJoin, changingHitRateMatchesReference) {
  constexpr std::size_t kDistinctKeyCount = 900;
  constexpr std::size_t kProbeTupleCountPerRun = 3'000;
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kDistinctKeyCount, .multiplicity = 1, .seed = 5});
  std::vector<ProbeTuple> probe_tuples{};
  for (const double hit_fraction : std::array{1.0, 0.0, 1.0, 0.0}) {
    const std::vector<ProbeTuple> run_of_probe_tuples =
        dse::generate_probe_tuples({.distinct_build_key_count = kDistinctKeyCount,
                                    .probe_count = kProbeTupleCountPerRun,
                                    .hit_fraction = hit_fraction,
                                    .seed = 6});
    probe_tuples.insert(probe_tuples.end(), run_of_probe_tuples.begin(), run_of_probe_tuples.end());
  }
  expect_all_tables_match_reference(build_tuples, probe_tuples);
}

//______________________________________________________________________________________
// Intent: with fewer, as many and more workers than morsels, the parts of the parallel join together hold exactly the
// joined tuples of `hash_join`, and there is one part per worker.
TEST(HashJoin, parallelJoinMatchesSequentialJoin) {
  constexpr std::size_t kTupleCount = 7'200;
  constexpr std::size_t kMultiplicity = 2;
  const UnchainedHashTable table{
      dse::generate_build_tuples({.tuple_count = kTupleCount, .multiplicity = kMultiplicity, .seed = 7})};
  // 50'000 probe tuples are three full morsels of 16'384 tuples and a smaller one; 0 probe tuples are no morsel.
  for (const std::size_t probe_count : std::array<std::size_t, 2>{0, 50'000}) {
    const std::vector<ProbeTuple> probe_tuples =
        dse::generate_probe_tuples({.distinct_build_key_count = kTupleCount / kMultiplicity,
                                    .probe_count = probe_count,
                                    .hit_fraction = 0.5,
                                    .seed = 8});
    const std::vector<JoinedTuple> expected_joined_tuples = sort_joined_tuples(dse::hash_join(table, probe_tuples));
    for (const std::size_t worker_count : std::array<std::size_t, 3>{1, 4, 7}) {
      WorkerTeam team{worker_count};
      const std::vector<std::vector<JoinedTuple>> joined_tuples_of_worker =
          dse::parallel_hash_join(table, probe_tuples, team);
      EXPECT_EQ(joined_tuples_of_worker.size(), worker_count);
      std::vector<JoinedTuple> all_joined_tuples{};
      for (const std::vector<JoinedTuple>& joined_tuples : joined_tuples_of_worker) {
        all_joined_tuples.insert(all_joined_tuples.end(), joined_tuples.begin(), joined_tuples.end());
      }
      EXPECT_EQ(sort_joined_tuples(std::move(all_joined_tuples)), expected_joined_tuples);
    }
  }
}

//______________________________________________________________________________________
// Intent: every table's joins match the reference joins when the probe side holds runs of equal keys, with several, one
// or no match per key, runs that cross a chunk border, and a part without repeated keys.
TEST(HashJoin, repeatedProbeKeysMatchReference) {
  constexpr std::size_t kTupleCount = 1'800;
  constexpr std::size_t kMultiplicity = 3;
  const std::vector<BuildTuple> build_tuples =
      dse::generate_build_tuples({.tuple_count = kTupleCount, .multiplicity = kMultiplicity, .seed = 9});
  const std::vector<ProbeTuple> distinct_probe_tuples = dse::generate_probe_tuples(
      {.distinct_build_key_count = kTupleCount / kMultiplicity, .probe_count = 1'500, .hit_fraction = 0.6, .seed = 10});
  std::vector<ProbeTuple> probe_tuples{};
  for (const ProbeTuple& distinct_probe_tuple : distinct_probe_tuples) {
    // Runs of 1 to 7 tuples, so that no run length divides the chunk size of the join throughout.
    const std::size_t run_length = 1 + (distinct_probe_tuple.payload.bits % 7);
    for ([[maybe_unused]] const std::size_t run_index : std::views::iota(std::size_t{0}, run_length)) {
      probe_tuples.push_back(ProbeTuple{.key = distinct_probe_tuple.key, .payload = Payload{probe_tuples.size()}});
    }
  }
  probe_tuples.insert(probe_tuples.end(), distinct_probe_tuples.begin(), distinct_probe_tuples.end());
  expect_all_tables_match_reference(build_tuples, probe_tuples);
}
