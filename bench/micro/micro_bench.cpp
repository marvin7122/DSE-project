// Google Benchmark suite for continuous performance tracking with CodSpeed (`.github/workflows/codspeed.yml`).
//
// The cases cover every performance question of the project that a single-threaded CPU simulation can answer
// honestly, mostly on the paper's table size (720'720 tuples of 32 bytes, Birler et al., Section 4). The full mapping
// from question to case stands in `bench/micro/README.md`; in short:
//   hash_64, hash_32             one hash per key, both hash functions of Figure 8 (overhead tripwires only: in a real
//                                probe the hash hides under the cache miss)
//   build_<table>                single-threaded build from the paper's build side
//   probe_<table>/<case>         probes without a partner (miss), half of them with one partner (half), all with one
//                                partner (hit_m1), all with eight partners (hit_m8) — the probe KPIs of `kpi_bench`
//   probe_<table>_selectivity    the probe curve of Figure 5 between the KPIs: hit fractions 0.05, 0.1 and 0.25
//   probe_<table>_multiplicity   the probe curve of Figure 3 between the KPIs: 2, 4 and 16 tuples per key
//   probe_<table>_large          probes into a table of ten times the paper's size, larger than the L3 cache, as the
//                                `*_large` KPIs of `kpi_bench` (the simulation models the caches, so the random
//                                accesses into the big table are priced like the hardware prices them)
//   join_<table>/<case>          the materializing hash join of `bench/join_bench.cpp` (probe plus one 16-byte
//                                output tuple per match), not only the match count; `semi_join_*` and `anti_join_*`
//                                measure the existence joins
//   *_zipf, *_heavy              skewed key frequencies (Zipf exponent 0.99, one key with 10 % of all tuples), the
//                                robustness workloads of `bench/skew_bench.cpp`
//   build_*_{sorted,grouped}     build from input that is sorted or grouped by key instead of shuffled, and probes
//   probe_*_sorted               into the table that such a build produces (`bench/input_order_bench.cpp`)
//   *_tuple<bytes>               build tuples of 16, 64, 128 and 256 bytes instead of the paper's 32
//   *_narrow                     32-bit join keys instead of 64-bit ones (`bench/narrow_key_bench.cpp`)
// Not here, because CodSpeed's CPU simulation runs one thread at a time and models neither the hardware prefetchers,
// nor streaming stores, nor huge pages, nor page faults: the parallel build and join (Figure 12, five KPIs), fresh
// versus reused allocation, and the hardware effect of the batched probe (here `probe_unchained_batched` tracks its
// instruction overhead only; its purpose is memory-level parallelism, which a serial simulation cannot credit). The
// A/B protocol of `research/PROTOCOL.md` on the benchmark server stays the evidence for all of those, and the sweeps
// of the `bench/*_bench.cpp` programs stay the source of the report's plots.
//
// Every probe and join case checks its match total and reports an error instead of a time if the total is wrong, so
// that a broken optimization cannot report a time, as in `kpi_bench`.
//
// Run locally with `make micro`; the usual Google Benchmark options work, for example `--benchmark_filter=probe`.

#include <benchmark/benchmark.h>

#include <algorithm>      // std::ranges::transform
#include <array>          // std::array
#include <cmath>          // std::llround
#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint32_t, std::uint8_t, std::uint64_t
#include <numeric>        // std::reduce
#include <random>         // std::mt19937_64, std::uniform_int_distribution
#include <ranges>         // std::views::iota, std::views::transform, std::ranges::to
#include <span>           // std::span
#include <unordered_map>  // std::unordered_map
#include <vector>         // std::vector

#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "hash_join.h"              // dse::hash_join, dse::semi_join, dse::anti_join
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinKey, dse::NarrowBuildTuple, dse::NarrowJoinKey, ...
#include "key_hash.h"               // dse::compute_key_hash
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "swiss_hash_table.h"       // dse::SwissHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable, dse::PaperUnchainedHashTable, ...
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_keys, dse::get_distinct_key, ...

namespace {

using dse::BuildTuple;
using dse::JoinKey;

constexpr std::size_t kBuildTupleCount = 720'720;  // The table size of the paper (Section 4).
// The probes per iteration: a quarter of the paper's 4'194'304, so that all cases together stay within about a minute
// in the CPU simulation, which runs much slower than the hardware. The cost per probe stays the same, because the probe
// keys are spread at random over the whole table either way.
constexpr std::size_t kProbeCount = 1'048'576;
constexpr std::size_t kHighMultiplicity = 8;    // Figure 3 at multiplicity 8, as `probe_hit_m8_ns` of `kpi_bench`.
constexpr std::size_t kHashedKeyCount = 4'096;  // Keys per iteration of the hash cases; 32 KiB, so they stay cached.
constexpr std::uint64_t kSeed = 2024;           // Seed of every generated build side and probe side.

// Ten times the paper's table size, so that the table is larger than the L3 cache, as in the `*_large` KPIs.
constexpr std::size_t kLargeBuildTupleCount = 7'207'200;
// The probes per iteration of the large and join cases: a quarter of `kProbeCount`. The large probes stay spread at
// random over the whole table, so their cost per probe is the same; the join cases additionally write one output
// tuple per match, 32 MiB at multiplicity 8, and the simulation prices every written byte.
constexpr std::size_t kSmallProbeCount = 262'144;
// The probes per iteration of the skew cases. Under Zipf popularity one probe finds about 80 matches on average (the
// frequent keys are also probed often), so 65'536 probes already visit millions of tuples.
constexpr std::size_t kSkewProbeCount = 65'536;
// The probes of the chained Zipf case: a prefix of the same shuffled keys. A chained probe follows the whole chain
// of its bucket, so at `kSkewProbeCount` probes a single iteration takes 18 s on hardware and minutes in the CPU
// simulation; the prefix follows the same distribution because the generator shuffles the keys.
constexpr std::size_t kChainedSkewProbeCount = 4'096;
constexpr double kZipfExponent = 0.99;  // The skewed sweep point of `bench/skew_bench.cpp` (experiment 031).
// The distinct keys of the Zipf build side: an average of eight tuples per key, as in `skew_bench`, so that exponent
// 0 would restate the multiplicity-8 workload.
constexpr std::size_t kZipfDistinctKeyCount = kBuildTupleCount / 8;
constexpr std::size_t kHeavyKeyTupleCount = kBuildTupleCount / 10;  // One key with 10 % of all build tuples.
// The probes of the heavy-hitter hit case: every probe scans all tuples of the heavy key, so 256 probes already
// compare about 18 million tuples.
constexpr std::size_t kHeavyProbeCount = 256;

// Represents a probe case of the KPIs: which build side is probed, and how many probes find a partner.
enum class ProbeCase : std::uint8_t { kMiss, kHalf, kHitM1, kHitM8 };

// Represents the workload parameters of one probe case.
struct ProbeCaseSetup {
  std::size_t multiplicity{1};  // Tuples per distinct build key.
  std::size_t hit_count{};      // Probes that find a partner; each finds `multiplicity` of them.
};

//______________________________________________________________________________________________________________________
// Return the workload parameters of `probe_case`.
constexpr ProbeCaseSetup get_setup(ProbeCase probe_case) {
  switch (probe_case) {
    case ProbeCase::kMiss:
      return {.multiplicity = 1, .hit_count = 0};
    case ProbeCase::kHalf:
      return {.multiplicity = 1, .hit_count = kProbeCount / 2};
    case ProbeCase::kHitM1:
      return {.multiplicity = 1, .hit_count = kProbeCount};
    case ProbeCase::kHitM8:
      return {.multiplicity = kHighMultiplicity, .hit_count = kProbeCount};
  }
  return {};
}

//______________________________________________________________________________________________________________________
// Return the build side of the paper with `multiplicity` tuples per distinct key, which must be 1 or
// `kHighMultiplicity`. Both build sides are generated on the first call, outside of any measurement.
const std::vector<BuildTuple>& get_build_tuples(std::size_t multiplicity) {
  static const std::vector<BuildTuple> unique_key_tuples =
      dse::generate_build_tuples({.tuple_count = kBuildTupleCount, .multiplicity = 1, .seed = kSeed});
  static const std::vector<BuildTuple> duplicate_key_tuples =
      dse::generate_build_tuples({.tuple_count = kBuildTupleCount, .multiplicity = kHighMultiplicity, .seed = kSeed});
  return multiplicity == 1 ? unique_key_tuples : duplicate_key_tuples;
}

//______________________________________________________________________________________________________________________
// Return the probe keys of `probe_case`. The keys of all cases are generated on the first call.
const std::vector<JoinKey>& get_probe_keys(ProbeCase probe_case) {
  const auto generate = [](ProbeCase generated_case) {
    const ProbeCaseSetup setup = get_setup(generated_case);
    // `kProbeCount` is a power of two, so `hit_fraction * kProbeCount` is exactly `hit_count`.
    return dse::generate_probe_keys(
        {.distinct_build_key_count = kBuildTupleCount / setup.multiplicity,
         .probe_count = kProbeCount,
         .hit_fraction = static_cast<double>(setup.hit_count) / static_cast<double>(kProbeCount),
         .seed = kSeed + 1});
  };
  static const std::array<std::vector<JoinKey>, 4> probe_keys_by_case = {
      generate(ProbeCase::kMiss), generate(ProbeCase::kHalf), generate(ProbeCase::kHitM1), generate(ProbeCase::kHitM8)};
  return probe_keys_by_case[static_cast<std::size_t>(probe_case)];
}

//______________________________________________________________________________________________________________________
// Return a table of type `Table` built from the build side with `multiplicity` tuples per key. The tables of both
// multiplicities are built on the first call, outside of any measurement.
template <typename Table>
const Table& get_table(std::size_t multiplicity) {
  static const Table unique_key_table{std::span<const BuildTuple>{get_build_tuples(1)}};
  static const Table duplicate_key_table{std::span<const BuildTuple>{get_build_tuples(kHighMultiplicity)}};
  return multiplicity == 1 ? unique_key_table : duplicate_key_table;
}

//______________________________________________________________________________________________________________________
// Report `items_per_iteration` processed items per iteration, so that Google Benchmark prints a rate per tuple or
// probe next to the time per iteration.
void report_items(benchmark::State& state, std::size_t items_per_iteration) {
  state.SetItemsProcessed(state.iterations() * static_cast<benchmark::IterationCount>(items_per_iteration));
}

//______________________________________________________________________________________________________________________
// Measure hashing `kHashedKeyCount` keys of type `Key` (`JoinKey` or `NarrowJoinKey`) with `compute_key_hash`.
template <typename Key>
void measure_hash(benchmark::State& state) {
  const std::vector<Key> keys =
      std::views::iota(std::size_t{0}, kHashedKeyCount) | std::views::transform([](std::size_t index) {
        const std::uint64_t key_bits = dse::get_distinct_key(static_cast<std::uint64_t>(index)).bits;
        return Key{static_cast<decltype(Key::bits)>(key_bits)};
      }) |
      std::ranges::to<std::vector>();
  for ([[maybe_unused]] const auto iteration : state) {
    // The sum consumes every hash, so that the compiler cannot drop one.
    std::uint64_t hash_sum = 0;
    for (const Key key : keys) {
      hash_sum += dse::compute_key_hash(key).bits;
    }
    benchmark::DoNotOptimize(hash_sum);
  }
  report_items(state, keys.size());
}

//______________________________________________________________________________________________________________________
// Measure building a table of type `Table` from the paper's build side with the calling thread alone. Each iteration
// builds into fresh memory and frees it again, so the time includes the allocation, as `build_fresh_ns_per_tuple` does.
template <typename Table>
void measure_build(benchmark::State& state) {
  const std::vector<BuildTuple>& build_tuples = get_build_tuples(1);
  for ([[maybe_unused]] const auto iteration : state) {
    const Table table{std::span<const BuildTuple>{build_tuples}};
    const Table* table_address = &table;
    benchmark::DoNotOptimize(table_address);
    benchmark::ClobberMemory();
  }
  report_items(state, build_tuples.size());
}

//______________________________________________________________________________________________________________________
// Measure probing a table of type `Table` with the keys of `probe_case`, one `count_matches` call per key.
template <typename Table>
void measure_probes(benchmark::State& state, ProbeCase probe_case) {
  const ProbeCaseSetup setup = get_setup(probe_case);
  const Table& table = get_table<Table>(setup.multiplicity);
  const std::vector<JoinKey>& probe_keys = get_probe_keys(probe_case);
  for ([[maybe_unused]] const auto iteration : state) {
    std::size_t match_count = 0;
    for (const JoinKey probe_key : probe_keys) {
      match_count += table.count_matches(probe_key);
    }
    benchmark::DoNotOptimize(match_count);
    if (match_count != setup.hit_count * setup.multiplicity) {
      state.SkipWithError("wrong match count: the table is broken");
      break;
    }
  }
  report_items(state, probe_keys.size());
}

//______________________________________________________________________________________________________________________
// Measure probing the unchained table with the keys of `probe_case` through the pipelined `count_matches_batched`.
void measure_batched_probes(benchmark::State& state, ProbeCase probe_case) {
  const ProbeCaseSetup setup = get_setup(probe_case);
  const dse::UnchainedHashTable& table = get_table<dse::UnchainedHashTable>(setup.multiplicity);
  const std::vector<JoinKey>& probe_keys = get_probe_keys(probe_case);
  for ([[maybe_unused]] const auto iteration : state) {
    const std::vector<std::size_t> match_counts = table.count_matches_batched(probe_keys);
    std::size_t match_count = std::reduce(match_counts.begin(), match_counts.end(), std::size_t{0});
    benchmark::DoNotOptimize(match_count);
    if (match_count != setup.hit_count * setup.multiplicity) {
      state.SkipWithError("wrong match count: the table is broken");
      break;
    }
  }
  report_items(state, probe_keys.size());
}

//______________________________________________________________________________________________________________________
// Measure building a table of type `Table` from `build_tuples`, as `measure_build`, for a build side other than the
// paper's (a sorted, skewed, large, wide-tuple or narrow-key one).
template <typename Table, typename Tuple>
void measure_build_from(benchmark::State& state, std::span<const Tuple> build_tuples) {
  for ([[maybe_unused]] const auto iteration : state) {
    const Table table{build_tuples};
    const Table* table_address = &table;
    benchmark::DoNotOptimize(table_address);
    benchmark::ClobberMemory();
  }
  report_items(state, build_tuples.size());
}

//______________________________________________________________________________________________________________________
// Measure probing `table` with `probe_keys`, one `count_matches` call per key, and check the match total against
// `expected_match_count`, as `measure_probes`, for a workload whose expected total is not a `ProbeCase` product.
template <typename Table, typename Key>
void measure_probes_on(benchmark::State& state, const Table& table, std::span<const Key> probe_keys,
                       std::size_t expected_match_count) {
  for ([[maybe_unused]] const auto iteration : state) {
    std::size_t match_count = 0;
    for (const Key probe_key : probe_keys) {
      match_count += table.count_matches(probe_key);
    }
    benchmark::DoNotOptimize(match_count);
    if (match_count != expected_match_count) {
      state.SkipWithError("wrong match count: the table is broken");
      break;
    }
  }
  report_items(state, probe_keys.size());
}

// Represents a hit fraction between the probe KPIs, on the selectivity axis of Figure 5.
enum class SelectivityCase : std::uint8_t { kSel05, kSel10, kSel25 };

//______________________________________________________________________________________________________________________
// Return the hit fraction of `selectivity_case`.
constexpr double get_hit_fraction(SelectivityCase selectivity_case) {
  switch (selectivity_case) {
    case SelectivityCase::kSel05:
      return 0.05;
    case SelectivityCase::kSel10:
      return 0.1;
    case SelectivityCase::kSel25:
      return 0.25;
  }
  return 0.0;
}

//______________________________________________________________________________________________________________________
// Return the probe keys of `selectivity_case` over the paper's build side (multiplicity 1).
const std::vector<JoinKey>& get_selectivity_probe_keys(SelectivityCase selectivity_case) {
  const auto generate = [](SelectivityCase generated_case) {
    return dse::generate_probe_keys({.distinct_build_key_count = kBuildTupleCount,
                                     .probe_count = kProbeCount,
                                     .hit_fraction = get_hit_fraction(generated_case),
                                     .seed = kSeed + 1});
  };
  static const std::array<std::vector<JoinKey>, 3> probe_keys_by_case = {
      generate(SelectivityCase::kSel05), generate(SelectivityCase::kSel10), generate(SelectivityCase::kSel25)};
  return probe_keys_by_case[static_cast<std::size_t>(selectivity_case)];
}

//______________________________________________________________________________________________________________________
// Measure probing a table of type `Table` at the hit fraction of `selectivity_case`. Together with the KPIs (hit
// fractions 0, 0.5 and 1) the cases span the selectivity axis of Figure 5, along which the Bloom filter turns from
// the hot path (every probe rejected by one tag test) into pure overhead (every probe passes it).
template <typename Table>
void measure_selectivity_probes(benchmark::State& state, SelectivityCase selectivity_case) {
  // The generator rounds `hit_fraction * probe_count`, so the expected hit count rounds the same way.
  const auto expected_match_count =
      static_cast<std::size_t>(std::llround(get_hit_fraction(selectivity_case) * static_cast<double>(kProbeCount)));
  measure_probes_on(state, get_table<Table>(1), std::span<const JoinKey>{get_selectivity_probe_keys(selectivity_case)},
                    expected_match_count);
}

//______________________________________________________________________________________________________________________
// Return the build side of the paper with 2, 4 or 16 tuples per distinct key (`multiplicity` must be one of them).
const std::vector<BuildTuple>& get_multiplicity_build_tuples(std::size_t multiplicity) {
  static const std::vector<BuildTuple> multiplicity_2_tuples =
      dse::generate_build_tuples({.tuple_count = kBuildTupleCount, .multiplicity = 2, .seed = kSeed});
  static const std::vector<BuildTuple> multiplicity_4_tuples =
      dse::generate_build_tuples({.tuple_count = kBuildTupleCount, .multiplicity = 4, .seed = kSeed});
  static const std::vector<BuildTuple> multiplicity_16_tuples =
      dse::generate_build_tuples({.tuple_count = kBuildTupleCount, .multiplicity = 16, .seed = kSeed});
  if (multiplicity == 2) {
    return multiplicity_2_tuples;
  }
  if (multiplicity == 4) {
    return multiplicity_4_tuples;
  }
  return multiplicity_16_tuples;
}

//______________________________________________________________________________________________________________________
// Return a table of type `Table` built from the build side with `multiplicity` tuples per key (2, 4 or 16).
template <typename Table>
const Table& get_multiplicity_table(std::size_t multiplicity) {
  static const Table multiplicity_2_table{std::span<const BuildTuple>{get_multiplicity_build_tuples(2)}};
  static const Table multiplicity_4_table{std::span<const BuildTuple>{get_multiplicity_build_tuples(4)}};
  static const Table multiplicity_16_table{std::span<const BuildTuple>{get_multiplicity_build_tuples(16)}};
  if (multiplicity == 2) {
    return multiplicity_2_table;
  }
  if (multiplicity == 4) {
    return multiplicity_4_table;
  }
  return multiplicity_16_table;
}

//______________________________________________________________________________________________________________________
// Return probe keys that all find a partner in the build side with `multiplicity` tuples per key (2, 4 or 16).
const std::vector<JoinKey>& get_multiplicity_probe_keys(std::size_t multiplicity) {
  const auto generate = [](std::size_t generated_multiplicity) {
    return dse::generate_probe_keys({.distinct_build_key_count = kBuildTupleCount / generated_multiplicity,
                                     .probe_count = kProbeCount,
                                     .hit_fraction = 1.0,
                                     .seed = kSeed + 1});
  };
  static const std::vector<JoinKey> multiplicity_2_keys = generate(2);
  static const std::vector<JoinKey> multiplicity_4_keys = generate(4);
  static const std::vector<JoinKey> multiplicity_16_keys = generate(16);
  if (multiplicity == 2) {
    return multiplicity_2_keys;
  }
  if (multiplicity == 4) {
    return multiplicity_4_keys;
  }
  return multiplicity_16_keys;
}

//______________________________________________________________________________________________________________________
// Measure probing a table of type `Table` whose keys each have `multiplicity` tuples, the axis of Figure 3 between
// the KPIs at 1 and 8: a probe scans ever more tuples of one slot (unchained) or follows an ever longer chain of
// scattered tuples (chained).
template <typename Table>
void measure_multiplicity_probes(benchmark::State& state, std::size_t multiplicity) {
  measure_probes_on(state, get_multiplicity_table<Table>(multiplicity),
                    std::span<const JoinKey>{get_multiplicity_probe_keys(multiplicity)}, kProbeCount * multiplicity);
}

//______________________________________________________________________________________________________________________
// Return the build side of ten times the paper's size, one tuple per distinct key, as in the `*_large` KPIs.
const std::vector<BuildTuple>& get_large_build_tuples() {
  static const std::vector<BuildTuple> large_tuples =
      dse::generate_build_tuples({.tuple_count = kLargeBuildTupleCount, .multiplicity = 1, .seed = kSeed});
  return large_tuples;
}

//______________________________________________________________________________________________________________________
// Return a table of type `Table` built from the large build side.
template <typename Table>
const Table& get_large_table() {
  static const Table large_table{std::span<const BuildTuple>{get_large_build_tuples()}};
  return large_table;
}

//______________________________________________________________________________________________________________________
// Return the probe keys of the large cases: all without a partner (`all_hit` is false) or all with one.
const std::vector<JoinKey>& get_large_probe_keys(bool all_hit) {
  static const std::vector<JoinKey> miss_keys =
      dse::generate_probe_keys({.distinct_build_key_count = kLargeBuildTupleCount,
                                .probe_count = kSmallProbeCount,
                                .hit_fraction = 0.0,
                                .seed = kSeed + 1});
  static const std::vector<JoinKey> hit_keys =
      dse::generate_probe_keys({.distinct_build_key_count = kLargeBuildTupleCount,
                                .probe_count = kSmallProbeCount,
                                .hit_fraction = 1.0,
                                .seed = kSeed + 1});
  return all_hit ? hit_keys : miss_keys;
}

//______________________________________________________________________________________________________________________
// Measure probing the large table of type `Table`, whose directory and tuples do not fit into the L3 cache, so that
// nearly every probe pays the full random-access cost of the layout.
template <typename Table>
void measure_large_probes(benchmark::State& state, bool all_hit) {
  measure_probes_on(state, get_large_table<Table>(), std::span<const JoinKey>{get_large_probe_keys(all_hit)},
                    all_hit ? kSmallProbeCount : std::size_t{0});
}

//______________________________________________________________________________________________________________________
// Return the number of probes of `probe_case` that find a partner when the case runs with `kSmallProbeCount` probes
// instead of `kProbeCount` (the join cases below).
std::size_t get_join_hit_count(ProbeCase probe_case) {
  const double hit_fraction = static_cast<double>(get_setup(probe_case).hit_count) / static_cast<double>(kProbeCount);
  return static_cast<std::size_t>(std::llround(hit_fraction * static_cast<double>(kSmallProbeCount)));
}

//______________________________________________________________________________________________________________________
// Return the probe tuples of `probe_case` for the join measurements: the probe keys of the case at
// `kSmallProbeCount`, each with its row number as payload.
const std::vector<dse::ProbeTuple>& get_join_probe_tuples(ProbeCase probe_case) {
  const auto generate = [](ProbeCase generated_case) {
    const ProbeCaseSetup setup = get_setup(generated_case);
    return dse::generate_probe_tuples(
        {.distinct_build_key_count = kBuildTupleCount / setup.multiplicity,
         .probe_count = kSmallProbeCount,
         .hit_fraction = static_cast<double>(setup.hit_count) / static_cast<double>(kProbeCount),
         .seed = kSeed + 1});
  };
  static const std::array<std::vector<dse::ProbeTuple>, 4> probe_tuples_by_case = {
      generate(ProbeCase::kMiss), generate(ProbeCase::kHalf), generate(ProbeCase::kHitM1), generate(ProbeCase::kHitM8)};
  return probe_tuples_by_case[static_cast<std::size_t>(probe_case)];
}

//______________________________________________________________________________________________________________________
// Measure joining the probe side of `probe_case` against a table of type `Table` with `hash_join`, which writes one
// 16-byte output tuple per match, as `bench/join_bench.cpp` measures on the server. The probe cases above only count
// the matches, so they price neither the payload loads nor the output stores of a real join.
template <typename Table>
void measure_join(benchmark::State& state, ProbeCase probe_case) {
  const ProbeCaseSetup setup = get_setup(probe_case);
  const Table& table = get_table<Table>(setup.multiplicity);
  const std::vector<dse::ProbeTuple>& probe_tuples = get_join_probe_tuples(probe_case);
  const std::size_t expected_output_count = get_join_hit_count(probe_case) * setup.multiplicity;
  for ([[maybe_unused]] const auto iteration : state) {
    const std::vector<dse::JoinedTuple> joined_tuples =
        dse::hash_join(table, std::span<const dse::ProbeTuple>{probe_tuples});
    // The data pointer escapes, so the compiler must materialize every output tuple.
    benchmark::DoNotOptimize(joined_tuples.data());
    benchmark::ClobberMemory();
    if (joined_tuples.size() != expected_output_count) {
      state.SkipWithError("wrong output count: the join is broken");
      break;
    }
  }
  report_items(state, probe_tuples.size());
}

//______________________________________________________________________________________________________________________
// Measure the semi join of the probe side of `probe_case` against the unchained table: one output payload per probe
// tuple that has a partner, however many partners it has.
void measure_semi_join(benchmark::State& state, ProbeCase probe_case) {
  const ProbeCaseSetup setup = get_setup(probe_case);
  const dse::UnchainedHashTable& table = get_table<dse::UnchainedHashTable>(setup.multiplicity);
  const std::vector<dse::ProbeTuple>& probe_tuples = get_join_probe_tuples(probe_case);
  for ([[maybe_unused]] const auto iteration : state) {
    const std::vector<dse::Payload> matching_payloads =
        dse::semi_join(table, std::span<const dse::ProbeTuple>{probe_tuples});
    benchmark::DoNotOptimize(matching_payloads.data());
    benchmark::ClobberMemory();
    if (matching_payloads.size() != get_join_hit_count(probe_case)) {
      state.SkipWithError("wrong output count: the semi join is broken");
      break;
    }
  }
  report_items(state, probe_tuples.size());
}

//______________________________________________________________________________________________________________________
// Measure the anti join of the probe side of `probe_case` against the unchained table: one output payload per probe
// tuple without a partner, the complement of the semi join.
void measure_anti_join(benchmark::State& state, ProbeCase probe_case) {
  const ProbeCaseSetup setup = get_setup(probe_case);
  const dse::UnchainedHashTable& table = get_table<dse::UnchainedHashTable>(setup.multiplicity);
  const std::vector<dse::ProbeTuple>& probe_tuples = get_join_probe_tuples(probe_case);
  for ([[maybe_unused]] const auto iteration : state) {
    const std::vector<dse::Payload> unmatched_payloads =
        dse::anti_join(table, std::span<const dse::ProbeTuple>{probe_tuples});
    benchmark::DoNotOptimize(unmatched_payloads.data());
    benchmark::ClobberMemory();
    if (unmatched_payloads.size() != probe_tuples.size() - get_join_hit_count(probe_case)) {
      state.SkipWithError("wrong output count: the anti join is broken");
      break;
    }
  }
  report_items(state, probe_tuples.size());
}

//______________________________________________________________________________________________________________________
// Return how many matches the probes of `probe_keys` must find in a table built from `build_tuples`, counted from
// the key frequencies of the build side. The skewed workloads have no closed-form total like the uniform ones.
std::size_t count_expected_matches(std::span<const BuildTuple> build_tuples, std::span<const JoinKey> probe_keys) {
  std::unordered_map<std::uint64_t, std::size_t> tuple_count_by_key{};
  tuple_count_by_key.reserve(build_tuples.size());
  for (const BuildTuple& build_tuple : build_tuples) {
    ++tuple_count_by_key[build_tuple.key.bits];
  }
  std::size_t expected_match_count = 0;
  for (const JoinKey probe_key : probe_keys) {
    const auto tuple_count = tuple_count_by_key.find(probe_key.bits);
    expected_match_count += tuple_count == tuple_count_by_key.end() ? std::size_t{0} : tuple_count->second;
  }
  return expected_match_count;
}

//______________________________________________________________________________________________________________________
// Return the Zipf build side of `bench/skew_bench.cpp` at exponent `kZipfExponent`.
const std::vector<BuildTuple>& get_zipf_build_tuples() {
  static const std::vector<BuildTuple> zipf_tuples =
      dse::generate_zipfian_build_tuples({.tuple_count = kBuildTupleCount,
                                          .distinct_key_count = kZipfDistinctKeyCount,
                                          .zipf_exponent = kZipfExponent,
                                          .seed = kSeed});
  return zipf_tuples;
}

//______________________________________________________________________________________________________________________
// Return a table of type `Table` built from the Zipf build side.
template <typename Table>
const Table& get_zipf_table() {
  static const Table zipf_table{std::span<const BuildTuple>{get_zipf_build_tuples()}};
  return zipf_table;
}

//______________________________________________________________________________________________________________________
// Return probe keys whose popularity follows the Zipf frequencies of the build side at the same exponent (the
// frequent keys are also probed often), all of them with a partner.
const std::vector<JoinKey>& get_zipf_probe_keys() {
  static const std::vector<JoinKey> zipf_keys =
      dse::generate_zipfian_probe_keys({.distinct_build_key_count = kZipfDistinctKeyCount,
                                        .probe_count = kSkewProbeCount,
                                        .hit_fraction = 1.0,
                                        .zipf_exponent = kZipfExponent,
                                        .popularity_follows_build_frequency = true,
                                        .seed = kSeed + 1});
  return zipf_keys;
}

//______________________________________________________________________________________________________________________
// Measure probing the Zipf table of type `Table` with the first `probe_count` Zipf-popular keys: a few slots and
// chains hold most tuples and receive most probes, the robustness question of the paper's title.
template <typename Table>
void measure_zipf_probes(benchmark::State& state, std::size_t probe_count) {
  const std::span<const JoinKey> probe_keys = std::span<const JoinKey>{get_zipf_probe_keys()}.first(probe_count);
  const std::size_t expected_match_count =
      count_expected_matches(std::span<const BuildTuple>{get_zipf_build_tuples()}, probe_keys);
  measure_probes_on(state, get_zipf_table<Table>(), probe_keys, expected_match_count);
}

//______________________________________________________________________________________________________________________
// Return the heavy-hitter build side of `bench/skew_bench.cpp`: one key carries `kHeavyKeyTupleCount` tuples.
const std::vector<BuildTuple>& get_heavy_build_tuples() {
  static const std::vector<BuildTuple> heavy_tuples = dse::generate_heavy_hitter_build_tuples(
      {.tuple_count = kBuildTupleCount, .heavy_key_tuple_count = kHeavyKeyTupleCount, .seed = kSeed});
  return heavy_tuples;
}

//______________________________________________________________________________________________________________________
// Return a table of type `Table` built from the heavy-hitter build side.
template <typename Table>
const Table& get_heavy_table() {
  static const Table heavy_table{std::span<const BuildTuple>{get_heavy_build_tuples()}};
  return heavy_table;
}

//______________________________________________________________________________________________________________________
// Measure probing the heavy key itself: every probe scans the one slot (unchained) or follows the one chain
// (chained) that holds 10 % of all tuples, the worst single probe of the table.
template <typename Table>
void measure_heavy_probes(benchmark::State& state) {
  static const std::vector<JoinKey> heavy_keys(kHeavyProbeCount, dse::get_distinct_key(0));
  measure_probes_on(state, get_heavy_table<Table>(), std::span<const JoinKey>{heavy_keys},
                    kHeavyProbeCount * kHeavyKeyTupleCount);
}

//______________________________________________________________________________________________________________________
// Return the paper's build side (multiplicity 1) sorted by key, as from a scan of a table clustered on the join key.
const std::vector<BuildTuple>& get_sorted_build_tuples() {
  static const std::vector<BuildTuple> sorted_tuples =
      dse::arrange_build_tuples(get_build_tuples(1), dse::BuildInputOrder::kSortedByKey);
  return sorted_tuples;
}

//______________________________________________________________________________________________________________________
// Return the paper's build side (multiplicity 1) grouped by key in random key order, as from a grouped input.
const std::vector<BuildTuple>& get_grouped_build_tuples() {
  static const std::vector<BuildTuple> grouped_tuples =
      dse::arrange_build_tuples(get_build_tuples(1), dse::BuildInputOrder::kGroupedByKey);
  return grouped_tuples;
}

//______________________________________________________________________________________________________________________
// Return a table of type `Table` built from the sorted build side.
template <typename Table>
const Table& get_sorted_table() {
  static const Table sorted_table{std::span<const BuildTuple>{get_sorted_build_tuples()}};
  return sorted_table;
}

//______________________________________________________________________________________________________________________
// Return the paper's build side with the key and payload of every tuple widened (or narrowed) to a tuple of
// `kByteCount` bytes, as `generate_tuples` of `bench/tuple_size_bench.cpp` does; the carried columns stay zero.
template <std::size_t kByteCount>
const std::vector<dse::SizedBuildTuple<kByteCount>>& get_sized_build_tuples() {
  static const std::vector<dse::SizedBuildTuple<kByteCount>> sized_tuples = [] {
    const std::vector<BuildTuple>& paper_tuples = get_build_tuples(1);
    std::vector<dse::SizedBuildTuple<kByteCount>> tuples(paper_tuples.size());
    std::ranges::transform(paper_tuples, tuples.begin(), [](const BuildTuple& paper_tuple) {
      return dse::SizedBuildTuple<kByteCount>{.key = paper_tuple.key, .payload = paper_tuple.payload};
    });
    return tuples;
  }();
  return sized_tuples;
}

//______________________________________________________________________________________________________________________
// Measure probing the unchained table over tuples of `kByteCount` bytes with the keys of the hit_m1 case: wider
// tuples put fewer tuples of a slot into one cache line, so a probe reads more lines to compare the same keys.
template <std::size_t kByteCount>
void measure_sized_probes(benchmark::State& state) {
  using SizedTable = dse::BasicUnchainedHashTable<dse::SizedBuildTuple<kByteCount>>;
  static const SizedTable sized_table{
      std::span<const dse::SizedBuildTuple<kByteCount>>{get_sized_build_tuples<kByteCount>()}};
  measure_probes_on(state, sized_table, std::span<const JoinKey>{get_probe_keys(ProbeCase::kHitM1)}, kProbeCount);
}

//______________________________________________________________________________________________________________________
// Return the 32-bit key of `key_index`, spread over all 32-bit numbers by the Murmur3 finalizer, as `get_key` of
// `bench/narrow_key_bench.cpp` does for its scattered distribution. Every step is invertible, so different indices
// give different keys.
std::uint32_t get_narrow_key(std::uint32_t key_index) {
  std::uint32_t key = key_index;
  key = (key ^ (key >> 16U)) * 0x85EB'CA6BU;
  key = (key ^ (key >> 13U)) * 0xC2B2'AE35U;
  return key ^ (key >> 16U);
}

//______________________________________________________________________________________________________________________
// Return the narrow-key build side: one 32-byte tuple with a 32-bit key per index, in index order as in
// `bench/narrow_key_bench.cpp`, with the index as payload.
const std::vector<dse::NarrowBuildTuple>& get_narrow_build_tuples() {
  static const std::vector<dse::NarrowBuildTuple> narrow_tuples = [] {
    std::vector<dse::NarrowBuildTuple> tuples{};
    tuples.reserve(kBuildTupleCount);
    for (const std::size_t key_index : std::views::iota(std::size_t{0}, kBuildTupleCount)) {
      tuples.push_back(
          dse::NarrowBuildTuple{.key = dse::NarrowJoinKey{get_narrow_key(static_cast<std::uint32_t>(key_index))},
                                .payload = dse::Payload{key_index}});
    }
    return tuples;
  }();
  return narrow_tuples;
}

//______________________________________________________________________________________________________________________
// Return the unchained table over the narrow-key build side.
const dse::BasicUnchainedHashTable<dse::NarrowBuildTuple>& get_narrow_table() {
  static const dse::BasicUnchainedHashTable<dse::NarrowBuildTuple> narrow_table{
      std::span<const dse::NarrowBuildTuple>{get_narrow_build_tuples()}};
  return narrow_table;
}

//______________________________________________________________________________________________________________________
// Return narrow probe keys drawn uniformly from the build keys (`all_hit`) or from the indices behind them, which
// name keys absent from the build side.
const std::vector<dse::NarrowJoinKey>& get_narrow_probe_keys(bool all_hit) {
  const auto generate = [](bool keys_have_match) {
    const auto key_count = static_cast<std::uint32_t>(kBuildTupleCount);
    const std::uint32_t first_index = keys_have_match ? std::uint32_t{0} : key_count;
    std::mt19937_64 generator{kSeed + 1};
    std::uniform_int_distribution<std::uint32_t> key_indices{first_index, first_index + key_count - 1};
    std::vector<dse::NarrowJoinKey> keys{};
    keys.reserve(kProbeCount);
    for ([[maybe_unused]] const std::size_t probe_index : std::views::iota(std::size_t{0}, kProbeCount)) {
      keys.push_back(dse::NarrowJoinKey{get_narrow_key(key_indices(generator))});
    }
    return keys;
  };
  static const std::vector<dse::NarrowJoinKey> miss_keys = generate(false);
  static const std::vector<dse::NarrowJoinKey> hit_keys = generate(true);
  return all_hit ? hit_keys : miss_keys;
}

//______________________________________________________________________________________________________________________
// Measure probing the narrow-key table, the counterpart of `probe_unchained/miss` and `probe_unchained/hit_m1` at
// the same table and probe sizes, so that the two differ only in the key width and its hash function (Figure 8).
void measure_narrow_probes(benchmark::State& state, bool all_hit) {
  measure_probes_on(state, get_narrow_table(), std::span<const dse::NarrowJoinKey>{get_narrow_probe_keys(all_hit)},
                    all_hit ? kProbeCount : std::size_t{0});
}

// The registered cases. One plain function per case, so that every case has a short, stable name, which CodSpeed uses
// to follow a benchmark from commit to commit.

void hash_64(benchmark::State& state) { measure_hash<JoinKey>(state); }
void hash_32(benchmark::State& state) { measure_hash<dse::NarrowJoinKey>(state); }

void build_unchained(benchmark::State& state) { measure_build<dse::UnchainedHashTable>(state); }
void build_unchained_paper(benchmark::State& state) { measure_build<dse::PaperUnchainedHashTable>(state); }
void build_chained(benchmark::State& state) { measure_build<dse::ChainedHashTable>(state); }
void build_robin_hood(benchmark::State& state) { measure_build<dse::RobinHoodHashTable>(state); }
void build_swiss(benchmark::State& state) { measure_build<dse::SwissHashTable>(state); }

void probe_unchained(benchmark::State& state, ProbeCase probe_case) {
  measure_probes<dse::UnchainedHashTable>(state, probe_case);
}
void probe_unchained_batched(benchmark::State& state, ProbeCase probe_case) {
  measure_batched_probes(state, probe_case);
}
void probe_chained(benchmark::State& state, ProbeCase probe_case) {
  measure_probes<dse::ChainedHashTable>(state, probe_case);
}
void probe_robin_hood(benchmark::State& state, ProbeCase probe_case) {
  measure_probes<dse::RobinHoodHashTable>(state, probe_case);
}
void probe_swiss(benchmark::State& state, ProbeCase probe_case) {
  measure_probes<dse::SwissHashTable>(state, probe_case);
}

void probe_unchained_selectivity(benchmark::State& state, SelectivityCase selectivity_case) {
  measure_selectivity_probes<dse::UnchainedHashTable>(state, selectivity_case);
}
void probe_chained_selectivity(benchmark::State& state, SelectivityCase selectivity_case) {
  measure_selectivity_probes<dse::ChainedHashTable>(state, selectivity_case);
}

void probe_unchained_multiplicity(benchmark::State& state, std::size_t multiplicity) {
  measure_multiplicity_probes<dse::UnchainedHashTable>(state, multiplicity);
}
void probe_chained_multiplicity(benchmark::State& state, std::size_t multiplicity) {
  measure_multiplicity_probes<dse::ChainedHashTable>(state, multiplicity);
}

void build_unchained_large(benchmark::State& state) {
  measure_build_from<dse::UnchainedHashTable>(state, std::span<const BuildTuple>{get_large_build_tuples()});
}
void probe_unchained_large(benchmark::State& state, bool all_hit) {
  measure_large_probes<dse::UnchainedHashTable>(state, all_hit);
}
void probe_chained_large(benchmark::State& state, bool all_hit) {
  measure_large_probes<dse::ChainedHashTable>(state, all_hit);
}

void join_unchained(benchmark::State& state, ProbeCase probe_case) {
  measure_join<dse::UnchainedHashTable>(state, probe_case);
}
void join_unchained_paper(benchmark::State& state, ProbeCase probe_case) {
  measure_join<dse::PaperUnchainedHashTable>(state, probe_case);
}
void join_chained(benchmark::State& state, ProbeCase probe_case) {
  measure_join<dse::ChainedHashTable>(state, probe_case);
}
void join_robin_hood(benchmark::State& state, ProbeCase probe_case) {
  measure_join<dse::RobinHoodHashTable>(state, probe_case);
}
void semi_join_unchained(benchmark::State& state, ProbeCase probe_case) { measure_semi_join(state, probe_case); }
void anti_join_unchained(benchmark::State& state, ProbeCase probe_case) { measure_anti_join(state, probe_case); }

void build_unchained_zipf(benchmark::State& state) {
  measure_build_from<dse::UnchainedHashTable>(state, std::span<const BuildTuple>{get_zipf_build_tuples()});
}
void probe_unchained_zipf(benchmark::State& state) {
  measure_zipf_probes<dse::UnchainedHashTable>(state, kSkewProbeCount);
}
void probe_chained_zipf(benchmark::State& state) {
  measure_zipf_probes<dse::ChainedHashTable>(state, kChainedSkewProbeCount);
}
void build_unchained_heavy(benchmark::State& state) {
  measure_build_from<dse::UnchainedHashTable>(state, std::span<const BuildTuple>{get_heavy_build_tuples()});
}
void probe_unchained_heavy(benchmark::State& state) { measure_heavy_probes<dse::UnchainedHashTable>(state); }
void probe_chained_heavy(benchmark::State& state) { measure_heavy_probes<dse::ChainedHashTable>(state); }

void build_unchained_sorted(benchmark::State& state) {
  measure_build_from<dse::UnchainedHashTable>(state, std::span<const BuildTuple>{get_sorted_build_tuples()});
}
void build_unchained_grouped(benchmark::State& state) {
  measure_build_from<dse::UnchainedHashTable>(state, std::span<const BuildTuple>{get_grouped_build_tuples()});
}
void build_chained_sorted(benchmark::State& state) {
  measure_build_from<dse::ChainedHashTable>(state, std::span<const BuildTuple>{get_sorted_build_tuples()});
}
void probe_unchained_sorted(benchmark::State& state) {
  measure_probes_on(state, get_sorted_table<dse::UnchainedHashTable>(),
                    std::span<const JoinKey>{get_probe_keys(ProbeCase::kHitM1)}, kProbeCount);
}
void probe_chained_sorted(benchmark::State& state) {
  measure_probes_on(state, get_sorted_table<dse::ChainedHashTable>(),
                    std::span<const JoinKey>{get_probe_keys(ProbeCase::kHitM1)}, kProbeCount);
}

void build_unchained_tuple16(benchmark::State& state) {
  measure_build_from<dse::BasicUnchainedHashTable<dse::SizedBuildTuple<16>>>(
      state, std::span<const dse::SizedBuildTuple<16>>{get_sized_build_tuples<16>()});
}
void build_unchained_tuple64(benchmark::State& state) {
  measure_build_from<dse::BasicUnchainedHashTable<dse::SizedBuildTuple<64>>>(
      state, std::span<const dse::SizedBuildTuple<64>>{get_sized_build_tuples<64>()});
}
void build_unchained_tuple128(benchmark::State& state) {
  measure_build_from<dse::BasicUnchainedHashTable<dse::SizedBuildTuple<128>>>(
      state, std::span<const dse::SizedBuildTuple<128>>{get_sized_build_tuples<128>()});
}
void build_unchained_tuple256(benchmark::State& state) {
  measure_build_from<dse::BasicUnchainedHashTable<dse::SizedBuildTuple<256>>>(
      state, std::span<const dse::SizedBuildTuple<256>>{get_sized_build_tuples<256>()});
}
void probe_unchained_tuple16(benchmark::State& state) { measure_sized_probes<16>(state); }
void probe_unchained_tuple64(benchmark::State& state) { measure_sized_probes<64>(state); }
void probe_unchained_tuple128(benchmark::State& state) { measure_sized_probes<128>(state); }
void probe_unchained_tuple256(benchmark::State& state) { measure_sized_probes<256>(state); }

void build_unchained_narrow(benchmark::State& state) {
  measure_build_from<dse::BasicUnchainedHashTable<dse::NarrowBuildTuple>>(
      state, std::span<const dse::NarrowBuildTuple>{get_narrow_build_tuples()});
}
void probe_unchained_narrow(benchmark::State& state, bool all_hit) { measure_narrow_probes(state, all_hit); }

}  // namespace

BENCHMARK(hash_64);
BENCHMARK(hash_32);

BENCHMARK(build_unchained)->Unit(benchmark::kMillisecond);
BENCHMARK(build_unchained_paper)->Unit(benchmark::kMillisecond);
BENCHMARK(build_chained)->Unit(benchmark::kMillisecond);
BENCHMARK(build_robin_hood)->Unit(benchmark::kMillisecond);
BENCHMARK(build_swiss)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_unchained, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_unchained_batched, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_batched, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_batched, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_batched, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_chained, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_robin_hood, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_robin_hood, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_robin_hood, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_robin_hood, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_swiss, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_swiss, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_swiss, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_swiss, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_unchained_selectivity, sel_0_05, SelectivityCase::kSel05)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_selectivity, sel_0_10, SelectivityCase::kSel10)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_selectivity, sel_0_25, SelectivityCase::kSel25)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_selectivity, sel_0_05, SelectivityCase::kSel05)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_selectivity, sel_0_10, SelectivityCase::kSel10)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_selectivity, sel_0_25, SelectivityCase::kSel25)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(probe_unchained_multiplicity, m2, std::size_t{2})->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_multiplicity, m4, std::size_t{4})->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_multiplicity, m16, std::size_t{16})->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_multiplicity, m2, std::size_t{2})->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_multiplicity, m4, std::size_t{4})->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_multiplicity, m16, std::size_t{16})->Unit(benchmark::kMillisecond);

BENCHMARK(build_unchained_large)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_large, miss, false)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_large, hit, true)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_chained_large, hit, true)->Unit(benchmark::kMillisecond);

BENCHMARK_CAPTURE(join_unchained, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_unchained, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_unchained, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_unchained, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_unchained_paper, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_chained, miss, ProbeCase::kMiss)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_chained, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_chained, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(join_robin_hood, hit_m1, ProbeCase::kHitM1)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(semi_join_unchained, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(semi_join_unchained, hit_m8, ProbeCase::kHitM8)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(anti_join_unchained, half, ProbeCase::kHalf)->Unit(benchmark::kMillisecond);

BENCHMARK(build_unchained_zipf)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_zipf)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_chained_zipf)->Unit(benchmark::kMillisecond);
BENCHMARK(build_unchained_heavy)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_heavy)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_chained_heavy)->Unit(benchmark::kMillisecond);

BENCHMARK(build_unchained_sorted)->Unit(benchmark::kMillisecond);
BENCHMARK(build_unchained_grouped)->Unit(benchmark::kMillisecond);
BENCHMARK(build_chained_sorted)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_sorted)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_chained_sorted)->Unit(benchmark::kMillisecond);

BENCHMARK(build_unchained_tuple16)->Unit(benchmark::kMillisecond);
BENCHMARK(build_unchained_tuple64)->Unit(benchmark::kMillisecond);
BENCHMARK(build_unchained_tuple128)->Unit(benchmark::kMillisecond);
BENCHMARK(build_unchained_tuple256)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_tuple16)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_tuple64)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_tuple128)->Unit(benchmark::kMillisecond);
BENCHMARK(probe_unchained_tuple256)->Unit(benchmark::kMillisecond);

BENCHMARK(build_unchained_narrow)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_narrow, miss, false)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(probe_unchained_narrow, hit, true)->Unit(benchmark::kMillisecond);

BENCHMARK_MAIN();
