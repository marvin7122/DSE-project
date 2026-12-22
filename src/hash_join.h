#ifndef DSE_HASH_JOIN_H
#define DSE_HASH_JOIN_H

#include <algorithm>  // std::min
#include <atomic>     // std::atomic
#include <concepts>   // std::same_as
#include <cstddef>    // std::size_t
#include <ranges>     // std::views::adjacent, std::views::iota, std::views::stride
#include <span>       // std::span
#include <utility>    // std::move
#include <vector>     // std::vector

#include "join_tuple.h"   // dse::JoinedTuple, dse::JoinKey, dse::Payload, dse::ProbeTuple
#include "worker_team.h"  // dse::WorkerTeam

namespace dse {

// Represents a match visitor that ignores the payload of every match. The visitor exists as a named type only so
// that the `JoinBuildTable` concept below can probe a table with one concrete callable type.
struct PayloadIgnoringMatchVisitor {
  //______________________________________________________________________________________
  // Ignore the payload of one match, so that concept checking needs no match output.
  void operator()(Payload /*matching_payload*/) const {}
};

// Represents a hash table that a hash join can use as its build side: the table visits the payload of every tuple
// stored under a key (`for_each_match`) and counts the tuples stored under a key (`count_matches`).
//
// The `for_each_match` requirement names the concrete `PayloadIgnoringMatchVisitor` instead of quantifying over
// every callable that accepts a `Payload`, because a concept cannot express "for every callable type". A table
// whose `for_each_match` is generic over the visitor type, as all three tables of this project are, accepts the
// lambda of `hash_join` exactly when the table accepts the probe visitor, because both visitors are callable
// with one `Payload`. A table that only accepted the probe visitor would pass the concept and still fail inside
// `hash_join`; the concept therefore states the shape of the probe, not a proof for every visitor type.
//
// `count_matches` belongs to the concept because `semi_join` and `anti_join` test existence through the match
// count (see the limitation at `semi_join`).
template <typename Table>
concept JoinBuildTable = requires(const Table& table, JoinKey key, PayloadIgnoringMatchVisitor visitor) {
  table.for_each_match(key, visitor);
  { table.count_matches(key) } -> std::same_as<std::size_t>;
};

// Represents a match visitor that ignores the probe tuple and the payload of every match. It exists only so that the
// `BatchedProbeTable` concept can name one concrete callable type, like `PayloadIgnoringMatchVisitor`.
struct PairIgnoringMatchVisitor {
  //______________________________________________________________________________________
  // Ignore one match.
  void operator()(const ProbeTuple& /*probe_tuple*/, Payload /*build_payload*/) const {}
};

// Represents a build side that can also be probed with many probe tuples at once, which hides cache misses. Both probes
// report how many keys passed the filter of the table and can therefore have a match.
template <typename Table>
concept BatchedProbeTable =
    JoinBuildTable<Table> && requires(const Table& table, JoinKey key, PayloadIgnoringMatchVisitor payload_visitor,
                                      std::span<const ProbeTuple> probe_tuples, PairIgnoringMatchVisitor visitor) {
      { table.for_each_match(key, payload_visitor) } -> std::same_as<bool>;
      { table.for_each_match_batched(probe_tuples, visitor) } -> std::same_as<std::size_t>;
      { table.for_each_match_batched_by_runs(probe_tuples, visitor) } -> std::same_as<std::size_t>;
    };

//______________________________________________________________________________________
// Return whether probe tuples often have the same key as the tuple before them, judged by the first tuples of `chunk`.
inline bool has_many_repeated_keys(std::span<const ProbeTuple> chunk) {
  constexpr std::size_t kSampleSize = 64;
  constexpr std::size_t kLeastRepeatedKeyCount = kSampleSize / 4;
  // A chunk with fewer tuples than the sample is too short to gain anything.
  if (chunk.size() < kSampleSize) {
    return false;
  }
  std::size_t repeated_key_count = 0;
  for (const auto& [previous_tuple, probe_tuple] : chunk.first(kSampleSize) | std::views::adjacent<2>) {
    repeated_key_count += static_cast<std::size_t>(probe_tuple.key == previous_tuple.key);
  }
  return repeated_key_count >= kLeastRepeatedKeyCount;
}

//______________________________________________________________________________________
// Append one joined tuple to `joined_tuples` for every pair of a probe tuple and a build tuple of `table` with the same
// key, in probe order. `hash_join` and every worker of `parallel_hash_join` use this function.
template <JoinBuildTable Table>
void append_joined_tuples(const Table& table, std::span<const ProbeTuple> probe_tuples,
                          std::vector<JoinedTuple>& joined_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span appends nothing.
  // Append the pair of `probe_tuple` and one matching build tuple to the output.
  const auto append_match = [&joined_tuples](const ProbeTuple& probe_tuple, Payload build_payload) {
    joined_tuples.push_back(JoinedTuple{.build_payload = build_payload, .probe_payload = probe_tuple.payload});
  };
  if constexpr (BatchedProbeTable<Table>) {
    // Optimization E050 and E051: probe in blocks if many probe tuples match, because prefetching then hides the cache
    // misses, and key by key if few match, because the filter then rejects most keys before any tuple is loaded. The
    // number of keys that pass the filter in one chunk decides for the next chunk, so that the join also adapts to a
    // hit rate that changes on the way. Source: Chen et al., "Improving Hash Join Performance through Prefetching",
    // ICDE 2004 (group prefetching). Evidence: research/experiments/050-batched-join/ and
    // research/experiments/051-adaptive-join-probe/.
    constexpr std::size_t kChunkSize = 1024;
    constexpr std::size_t kLeastCandidateCountForBlocks = kChunkSize / 8;
    bool probe_in_blocks = true;
    for (const std::size_t chunk_start :
         std::views::iota(std::size_t{0}, probe_tuples.size()) | std::views::stride(kChunkSize)) {
      const std::span<const ProbeTuple> chunk =
          probe_tuples.subspan(chunk_start, std::min(kChunkSize, probe_tuples.size() - chunk_start));
      std::size_t candidate_count = 0;  // The probe tuples of this chunk whose key passed the filter.
      if (has_many_repeated_keys(chunk)) {
        candidate_count = table.for_each_match_batched_by_runs(chunk, append_match);
      } else if (probe_in_blocks) {
        candidate_count = table.for_each_match_batched(chunk, append_match);
      } else {
        for (const ProbeTuple& probe_tuple : chunk) {
          const bool passed_filter = table.for_each_match(
              probe_tuple.key,
              [&append_match, &probe_tuple](Payload build_payload) { append_match(probe_tuple, build_payload); });
          candidate_count += static_cast<std::size_t>(passed_filter);
        }
      }
      probe_in_blocks = candidate_count >= kLeastCandidateCountForBlocks;
    }
    return;
  }
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    // On a filter miss the probe returns before the visitor runs, so a rejected probe tuple touches no output.
    table.for_each_match(probe_tuple.key, [&append_match, &probe_tuple](Payload build_payload) {
      append_match(probe_tuple, build_payload);
    });
  }
}

//______________________________________________________________________________________
// Return one joined tuple per pair of a probe tuple and a build tuple of `table` with the same key (an inner
// join), by probing `table` once per probe tuple and materializing every match as one 16-byte payload pair.
// A probe tuple with `m` matching build tuples contributes `m` joined tuples; a probe tuple without a match
// contributes none. The output follows probe order, and the matches of one probe tuple follow the scan order of
// `table`, which is unspecified, so a caller must not rely on the order of the joined tuples.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<JoinedTuple> hash_join(const Table& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span yields empty output.
  std::vector<JoinedTuple> joined_tuples{};
  // Reserve one joined tuple per probe tuple, the exact size of a join in which every probe tuple finds one match. With
  // fewer matches, the unused pages are never touched; with more matches, the vector still grows.
  joined_tuples.reserve(probe_tuples.size());
  append_joined_tuples(table, probe_tuples, joined_tuples);
  return joined_tuples;
}

//______________________________________________________________________________________
// Return the joined tuples of `hash_join`, computed by all workers of `team`. The result has one part per worker. Which
// worker joins which probe tuples depends on the timing, so neither the parts nor their order are specified.
//
// The workers take morsels of the probe side from a shared counter, so that a slow worker does not hold up the others.
// Source: Leis et al., "Morsel-Driven Parallelism", SIGMOD 2014.
// Evidence: research/experiments/035-hash-join-parallel-probe/.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<std::vector<JoinedTuple>> parallel_hash_join(const Table& table,
                                                                       std::span<const ProbeTuple> probe_tuples,
                                                                       WorkerTeam& team) {
  // Nothing is assumed about the arguments: a team has at least one worker, and an empty probe span yields empty parts.
  constexpr std::size_t kMorselSize = std::size_t{1} << 14U;
  std::atomic<std::size_t> next_morsel_start{0};
  // `joined_tuples_of_worker[w]` = the output of worker `w`.
  std::vector<std::vector<JoinedTuple>> joined_tuples_of_worker(team.get_worker_count());
  team.run_on_every_worker([&](std::size_t worker_index) {
    // The worker collects its output in a local vector. Neighboring elements of `joined_tuples_of_worker` share a cache
    // line, which every appended tuple would otherwise move between the cores.
    std::vector<JoinedTuple> joined_tuples{};
    joined_tuples.reserve(probe_tuples.size() / joined_tuples_of_worker.size());
    // The counter orders no other memory access, so relaxed operations are enough; the team synchronizes the results.
    std::size_t morsel_start = next_morsel_start.fetch_add(kMorselSize, std::memory_order_relaxed);
    while (morsel_start < probe_tuples.size()) {
      const std::size_t morsel_size = std::min(kMorselSize, probe_tuples.size() - morsel_start);
      append_joined_tuples(table, probe_tuples.subspan(morsel_start, morsel_size), joined_tuples);
      morsel_start = next_morsel_start.fetch_add(kMorselSize, std::memory_order_relaxed);
    }
    joined_tuples_of_worker[worker_index] = std::move(joined_tuples);
  });
  return joined_tuples_of_worker;
}

//______________________________________________________________________________________
// Return the payload of every probe tuple that has at least one matching build tuple in `table` (a semi join),
// in probe order, one payload per probe tuple no matter how many build tuples match the probe tuple.
//
// Limitation: existence is `count_matches(key) > 0`, because `for_each_match` offers no way to stop a probe
// after the first match without changing the probe of every table. A probe tuple whose key has `m` build tuples
// therefore still costs the scan of all `m` duplicates, only the materialization of `m` joined tuples is saved.
// An early-exit probe is a separate experiment (research/experiments/034-hash-join-operator/README.md).
template <JoinBuildTable Table>
[[nodiscard]] std::vector<Payload> semi_join(const Table& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span yields empty output.
  // `matching_probe_payloads` holds the payload of every probe tuple with a match so far, in probe order.
  std::vector<Payload> matching_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    if (table.count_matches(probe_tuple.key) > 0) {
      matching_probe_payloads.push_back(probe_tuple.payload);
    }
  }
  return matching_probe_payloads;
}

//______________________________________________________________________________________
// Return the payload of every probe tuple that has no matching build tuple in `table` (an anti join), in probe
// order. Together, `semi_join` and `anti_join` partition the probe payloads: every probe payload occurs in
// exactly one of the two outputs. Existence is tested through `count_matches`, with the duplicate-scan cost
// stated at `semi_join`.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<Payload> anti_join(const Table& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span yields empty output.
  // `unmatched_probe_payloads` holds the payload of every probe tuple without a match so far, in probe order.
  std::vector<Payload> unmatched_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    if (table.count_matches(probe_tuple.key) == 0) {
      unmatched_probe_payloads.push_back(probe_tuple.payload);
    }
  }
  return unmatched_probe_payloads;
}

}  // namespace dse

#endif  // DSE_HASH_JOIN_H
