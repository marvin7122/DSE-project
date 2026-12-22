// Measure for which tables and hit rates probing in blocks is faster than probing key by key (experiment 039).
//
// The unchained table is probed key by key with `count_matches` and in blocks of 16 to 128 keys with
// `count_matches_batched`. Both variants add up all match counts. The batched probe receives 1'024 keys per call, as a
// query engine that works on batches of tuples would pass them, and writes their match counts to one buffer.
//
// Output: one CSV row per multiplicity, hit fraction and variant on standard output; an unknown argument such as
// `--help` prints the options. The program exits with 1 if two variants disagree on the number of matches.

#include <algorithm>    // std::min
#include <array>        // std::array
#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr, std::flush
#include <numeric>      // std::accumulate
#include <ranges>       // std::views::drop, std::views::iota, std::views::stride, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"     // dse::BenchmarkOptions
#include "join_tuple.h"            // dse::JoinKey
#include "perf_counters.h"         // dse::PerfCounterGroup
#include "probe_measurement.h"     // dse::measure_probes, dse::write_csv_fields
#include "unchained_hash_table.h"  // dse::UnchainedHashTable
#include "workload.h"              // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::JoinKey;
using dse::PerfCounterGroup;
using dse::ProbeMeasurement;
using dse::UnchainedHashTable;

constexpr std::size_t kKeysPerCall = 1024;  // The probe keys of one call of `count_matches_batched`.

// Represents one probe workload.
struct ProbeWorkload {
  std::size_t multiplicity{};  // The number of build tuples per key.
  double hit_fraction{};       // The share of probe keys with a match.
};

//______________________________________________________________________________________
// Return the cost per key of probing `table` with `probe_keys` in blocks of `kBlockSize` keys.
template <std::size_t kBlockSize>
ProbeMeasurement measure_batched_probes(const UnchainedHashTable& table, std::span<const JoinKey> probe_keys,
                                        const BenchmarkOptions& options, PerfCounterGroup& counters) {
  // `measure_probes` calls its function once per element, so every element stands for one call with many keys.
  const std::vector<JoinKey> calls((probe_keys.size() + kKeysPerCall - 1) / kKeysPerCall);
  std::array<std::size_t, kKeysPerCall> match_counts{};
  std::size_t next_key_index = 0;
  ProbeMeasurement measurement = dse::measure_probes(calls, options.repetition_count, counters, [&](JoinKey /*call*/) {
    const std::span<const JoinKey> call_keys =
        probe_keys.subspan(next_key_index, std::min(kKeysPerCall, probe_keys.size() - next_key_index));
    const std::span<std::size_t> call_counts = std::span{match_counts}.first(call_keys.size());
    table.count_matches_batched<kBlockSize>(call_keys, call_counts);
    next_key_index = (next_key_index + call_keys.size()) % probe_keys.size();
    return std::accumulate(call_counts.begin(), call_counts.end(), std::size_t{0});
  });
  // Convert the values per call into values per key.
  const double keys_per_call = static_cast<double>(probe_keys.size()) / static_cast<double>(calls.size());
  measurement.nanoseconds_per_probe /= keys_per_call;
  measurement.matches_per_probe /= keys_per_call;
  measurement.cycles_per_probe /= keys_per_call;
  measurement.instructions_per_probe /= keys_per_call;
  measurement.branch_misses_per_probe /= keys_per_call;
  measurement.last_level_misses_per_probe /= keys_per_call;
  measurement.level1_data_misses_per_probe /= keys_per_call;
  return measurement;
}

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per workload and variant; return 1 if the variants disagree on a match count.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << '\n';
    return 2;
  }
  const BenchmarkOptions& options = *parsed_options;
  PerfCounterGroup counters{};
  if (!counters.has_counters()) {
    std::cerr << "warning: hardware counters unavailable (see /proc/sys/kernel/perf_event_paranoid); "
                 "counter columns are 0\n";
  }

  constexpr std::array<ProbeWorkload, 4> kWorkloads{
      ProbeWorkload{.multiplicity = 1, .hit_fraction = 0.0}, ProbeWorkload{.multiplicity = 1, .hit_fraction = 0.5},
      ProbeWorkload{.multiplicity = 1, .hit_fraction = 1.0}, ProbeWorkload{.multiplicity = 8, .hit_fraction = 1.0}};
  std::cout << "tuple_count,multiplicity,hit_fraction,variant," << dse::kProbeMeasurementCsvHeader << '\n';
  for (const ProbeWorkload& workload : kWorkloads) {
    const UnchainedHashTable table{dse::generate_build_tuples(
        {.tuple_count = options.tuple_count, .multiplicity = workload.multiplicity, .seed = options.seed})};
    const std::vector<JoinKey> probe_keys =
        dse::generate_probe_keys({.distinct_build_key_count = options.tuple_count / workload.multiplicity,
                                  .probe_count = options.probe_count,
                                  .hit_fraction = workload.hit_fraction,
                                  .seed = options.seed + 1});
    const double expected_matches_per_probe = workload.hit_fraction * static_cast<double>(workload.multiplicity);
    bool all_variants_are_correct = true;
    // Print the row of `variant_name`, and check its match rate against the workload.
    const auto print_row = [&](std::string_view variant_name, const ProbeMeasurement& measurement) {
      std::cout << options.tuple_count << ',' << workload.multiplicity << ',' << workload.hit_fraction << ','
                << variant_name << ',';
      dse::write_csv_fields(std::cout, measurement);
      std::cout << '\n' << std::flush;  // So that a long run shows its progress.
      all_variants_are_correct =
          all_variants_are_correct && measurement.matches_per_probe == expected_matches_per_probe;
    };
    print_row("key_by_key",
              dse::measure_probes(probe_keys, options.repetition_count, counters,
                                  [&table](JoinKey probe_key) { return table.count_matches(probe_key); }));
    print_row("blocks_of_16", measure_batched_probes<16>(table, probe_keys, options, counters));
    print_row("blocks_of_32", measure_batched_probes<32>(table, probe_keys, options, counters));
    print_row("blocks_of_64", measure_batched_probes<64>(table, probe_keys, options, counters));
    print_row("blocks_of_128", measure_batched_probes<128>(table, probe_keys, options, counters));
    if (!all_variants_are_correct) {
      std::cerr << "error: a variant found a wrong number of matches\n";
      return 1;
    }
  }
  return 0;
}
