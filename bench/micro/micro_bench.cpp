// Google Benchmark suite for continuous performance tracking with CodSpeed (`.github/workflows/codspeed.yml`).
//
// The cases follow the single-threaded KPIs of `bench/kpi_bench.cpp` on the paper's table size (720'720 tuples of
// 32 bytes, Birler et al., Section 4), for the unchained table and its competitors:
//   hash_64, hash_32           one hash per key, both hash functions of Figure 8
//   build_<table>              single-threaded build from the paper's build side
//   probe_<table>/<case>       probes without a partner (miss), half of them with one partner (half), all with one
//                              partner (hit_m1), all with eight partners (hit_m8)
// The parallel builds are missing on purpose: CodSpeed's CPU simulation runs one thread at a time, so it cannot
// measure them. It also models neither the hardware prefetchers, nor streaming stores, nor huge pages, so the A/B
// protocol of `research/PROTOCOL.md` on the benchmark server stays the evidence for optimizations of that kind.
//
// Every probe case checks its match total and reports an error instead of a time if the total is wrong, so that a
// broken optimization cannot report a time, as in `kpi_bench`.
//
// Run locally with `make micro`; the usual Google Benchmark options work, for example `--benchmark_filter=probe`.

#include <benchmark/benchmark.h>

#include <array>    // std::array
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint8_t, std::uint64_t
#include <numeric>  // std::reduce
#include <ranges>   // std::views::iota, std::views::transform, std::ranges::to
#include <span>     // std::span
#include <vector>   // std::vector

#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinKey, dse::NarrowJoinKey
#include "key_hash.h"               // dse::compute_key_hash
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "swiss_hash_table.h"       // dse::SwissHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable, dse::PaperUnchainedHashTable
#include "workload.h"               // dse::generate_build_tuples, dse::generate_probe_keys, dse::get_distinct_key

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
  const std::vector<Key> keys = std::views::iota(std::uint64_t{0}, std::uint64_t{kHashedKeyCount}) |
                                std::views::transform([](std::uint64_t index) {
                                  const std::uint64_t key_bits = dse::get_distinct_key(index).bits;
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

// The registered cases. One plain function per case, so that every case has a short, stable name, which CodSpeed uses
// to follow a benchmark from commit to commit.

void hash_64(benchmark::State& state) { measure_hash<dse::JoinKey>(state); }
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

BENCHMARK_MAIN();
