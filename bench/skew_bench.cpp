// Measure the time per probe under skewed build and probe distributions (experiment 031): Zipfian key
// frequencies on the build side, Zipfian popularity on the probe side, and a single heavy-hitter build key.
//
// The uniform workloads of Figures 3 and 5 give every key the same multiplicity and every build key the same
// probe probability. Here the build exponent sweeps {0, 0.5, 0.99, 1.5}, the probe exponent {0, 0.99} with
// probe popularity either aligned with build frequency or decoupled by a seeded rank permutation, and the hit
// fraction is 0 or 1, at 90'090 distinct keys for the default 720'720 tuples (mean multiplicity 8, the
// multiplicity-8 workload of Figure 3 at both exponents 0). Heavy-hitter rows give one key 1 %, 10 % or 50 %
// of all tuples and probe that build uniformly. Popular probes should stay cache-resident and narrow the gaps
// between the tables; heavy build slots should saturate the 16-bit Bloom tag filter of the unchained table, so
// the filtered probe approaches `unchained_without_filter` on misses.
//
// Output: one CSV row per sweep point and table on standard output; an unknown argument such as `--help` prints
// the options. Build times are single runs, not medians; the tables are built once per build distribution and
// reused for every probe distribution over that build side. The Robin Hood table has no rows where one key is so
// frequent that its build would take minutes, and `probe_count` is smaller where a probe returns very many tuples.

#include <algorithm>    // std::max, std::ranges::find_if
#include <array>        // std::array
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <iostream>     // std::cout, std::cerr, std::flush
#include <ostream>      // std::ostream
#include <ranges>       // std::ranges::distance, std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"      // dse::BenchmarkOptions
#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinKey
#include "perf_counters.h"          // dse::PerfCounterGroup
#include "probe_measurement.h"      // dse::measure_probes, dse::write_csv_fields
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "workload.h"               // dse::generate_zipfian_build_tuples, dse::generate_zipfian_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::PerfCounterGroup;
using dse::ProbeMeasurement;
using dse::RobinHoodHashTable;
using dse::UnchainedHashTable;

// The Robin Hood table is measured only if no key has more tuples than this. It stores equal keys in adjacent slots, so
// inserting `m` tuples of one key takes about `m * m / 2` steps: 30 s for one build of 720'720 tuples with Zipf
// exponent 1.5 (`research/experiments/031-skew-workloads/partial_uncapped_720720.csv`).
constexpr std::size_t kMaxRobinHoodKeyTupleCount = 10'000;

// The probe keys of one sweep point are cut off once they have this many matches in total. If frequent keys are also
// probed often, one probe returns up to hundreds of thousands of tuples, and all requested probes would take hours.
constexpr std::size_t kMaxMatchCount = std::size_t{1} << 27U;

// Represents one probe distribution of the sweep.
struct ProbeSweepPoint {
  double probe_zipf_exponent{};  // Zipf exponent of the hit popularity; 0 gives uniform popularity.
  // Whether probe popularity rank `r` names build rank `r`; `false` decouples popularity from build frequency.
  bool popularity_follows_build_frequency{true};
  double hit_fraction{};  // Share of probe keys that find a join partner, 0 or 1 in this sweep.
};

// Represents one build distribution of the sweep, with the probe distributions measured over that build side.
struct BuildSweepPoint {
  std::string_view workload{};                        // The build generator: `zipfian` or `heavy_hitter`.
  double build_zipf_exponent{};                       // Zipf exponent of the build frequencies; 0 for heavy hitters.
  std::size_t heavy_key_tuple_count{};                // Tuples of the heavy-hitter key; 0 for Zipfian builds.
  std::size_t distinct_key_count{};                   // Number of distinct keys on the build side.
  std::vector<BuildTuple> build_tuples{};             // The generated build side.
  std::vector<ProbeSweepPoint> probe_sweep_points{};  // The probe distributions measured over the build side.
};

//______________________________________________________________________________________
// Return the wall-clock time in nanoseconds per tuple since `start_time`, so that build costs can be compared per
// tuple across table sizes.
double get_nanoseconds_per_tuple_since(std::chrono::steady_clock::time_point start_time, std::size_t tuple_count) {
  const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;
  return elapsed_time.count() / static_cast<double>(tuple_count);
}

//______________________________________________________________________________________
// Write the sweep variables of one CSV row and the table name to `output`, without a line break, so that the
// caller can append the build time and the probe measurement fields.
void write_row_prefix(std::ostream& output, const BuildSweepPoint& build_sweep_point,
                      const ProbeSweepPoint& probe_sweep_point, std::size_t probe_count, std::string_view table_name) {
  output << build_sweep_point.workload << ',' << build_sweep_point.build_zipf_exponent << ','
         << probe_sweep_point.probe_zipf_exponent << ','
         << (probe_sweep_point.popularity_follows_build_frequency ? "true" : "false") << ','
         << probe_sweep_point.hit_fraction << ',' << build_sweep_point.heavy_key_tuple_count << ','
         << build_sweep_point.distinct_key_count << ',' << probe_count << ',' << table_name << ',';
}

//______________________________________________________________________________________
// Return the shortest prefix of `probe_keys` that has at least `kMaxMatchCount` matches in `table`, or all keys if they
// have fewer matches. The generators shuffle the probe keys, so a prefix follows the same distribution.
std::span<const JoinKey> limit_match_count(std::span<const JoinKey> probe_keys, const UnchainedHashTable& table) {
  std::size_t match_count = 0;
  const auto last_probe_key = std::ranges::find_if(probe_keys, [&table, &match_count](JoinKey probe_key) {
    match_count += table.count_matches(probe_key);
    return match_count >= kMaxMatchCount;
  });
  if (last_probe_key == probe_keys.end()) {
    return probe_keys;
  }
  return probe_keys.first(static_cast<std::size_t>(std::ranges::distance(probe_keys.begin(), last_probe_key)) + 1);
}

//______________________________________________________________________________________
// Return the probe distributions that are measured over every Zipfian build side.
std::vector<ProbeSweepPoint> list_zipfian_probe_sweep_points() {
  // The full probe sweep {0, 0.99} x aligned {true, false} x hit fraction {0, 1}, without the combinations in
  // which a variable cannot change the probe distribution: at hit fraction 0 there is no hit popularity, and at
  // probe exponent 0 the rank alignment permutes ranks of equal popularity. Those combinations are measured
  // once, at probe exponent 0 and aligned popularity, instead of repeated under labels that change nothing.
  std::vector<ProbeSweepPoint> probe_sweep_points{};
  for (const double probe_zipf_exponent : std::array{0.0, 0.99}) {
    for (const bool popularity_follows_build_frequency : std::array{true, false}) {
      for (const double hit_fraction : std::array{0.0, 1.0}) {
        const bool popularity_is_meaningless =
            hit_fraction == 0.0 || probe_zipf_exponent == 0.0;  // No hits, or all ranks equally popular.
        if (popularity_is_meaningless && (probe_zipf_exponent != 0.0 || !popularity_follows_build_frequency)) {
          continue;
        }
        probe_sweep_points.push_back(
            ProbeSweepPoint{.probe_zipf_exponent = probe_zipf_exponent,
                            .popularity_follows_build_frequency = popularity_follows_build_frequency,
                            .hit_fraction = hit_fraction});
      }
    }
  }
  return probe_sweep_points;
}

}  // namespace

//______________________________________________________________________________________
// Print one CSV row per sweep point and per table; return 1 if the tables disagree on a match count.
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

  // Mean multiplicity 8 at every size: 90'090 distinct keys for the 720'720 tuples of the paper.
  const std::size_t zipfian_distinct_key_count = std::max(std::size_t{1}, options.tuple_count / 8);

  const std::vector<ProbeSweepPoint> zipfian_probe_sweep_points = list_zipfian_probe_sweep_points();

  std::vector<BuildSweepPoint> build_sweep_points{};
  for (const double build_zipf_exponent : std::array{0.0, 0.5, 0.99, 1.5}) {
    build_sweep_points.push_back(BuildSweepPoint{
        .workload = "zipfian",
        .build_zipf_exponent = build_zipf_exponent,
        .heavy_key_tuple_count = 0,
        .distinct_key_count = zipfian_distinct_key_count,
        .build_tuples = dse::generate_zipfian_build_tuples({.tuple_count = options.tuple_count,
                                                            .distinct_key_count = zipfian_distinct_key_count,
                                                            .zipf_exponent = build_zipf_exponent,
                                                            .seed = options.seed}),
        .probe_sweep_points = zipfian_probe_sweep_points});
  }
  // Heavy hitters are probed uniformly (probe exponent 0) at hit fractions 0 and 1, so that the heavy key is
  // one probe target among all distinct keys and the misses hash into arbitrary slots.
  const std::vector<ProbeSweepPoint> heavy_hitter_probe_sweep_points{
      ProbeSweepPoint{.probe_zipf_exponent = 0.0, .popularity_follows_build_frequency = true, .hit_fraction = 0.0},
      ProbeSweepPoint{.probe_zipf_exponent = 0.0, .popularity_follows_build_frequency = true, .hit_fraction = 1.0}};
  for (const std::size_t heavy_key_divisor : std::array{std::size_t{100}, std::size_t{10}, std::size_t{2}}) {
    const std::size_t heavy_key_tuple_count =
        std::max(std::size_t{1}, options.tuple_count / heavy_key_divisor);  // 1 %, 10 % and 50 % of all tuples.
    build_sweep_points.push_back(BuildSweepPoint{
        .workload = "heavy_hitter",
        .build_zipf_exponent = 0.0,
        .heavy_key_tuple_count = heavy_key_tuple_count,
        .distinct_key_count = options.tuple_count - heavy_key_tuple_count + 1,
        .build_tuples = dse::generate_heavy_hitter_build_tuples(
            {.tuple_count = options.tuple_count, .heavy_key_tuple_count = heavy_key_tuple_count, .seed = options.seed}),
        .probe_sweep_points = heavy_hitter_probe_sweep_points});
  }

  std::cout << "workload,build_zipf_exponent,probe_zipf_exponent,popularity_follows_build_frequency,hit_fraction,"
               "heavy_key_tuple_count,distinct_key_count,probe_count,table,build_ns_per_tuple,"
            << dse::kProbeMeasurementCsvHeader << '\n';
  for (const BuildSweepPoint& build_sweep_point : build_sweep_points) {
    const std::vector<BuildTuple>& build_tuples = build_sweep_point.build_tuples;

    // The tables do not depend on the probe distribution, so all three are built once per build distribution.
    const auto chained_build_start_time = std::chrono::steady_clock::now();
    const ChainedHashTable chained_table{build_tuples};
    const double chained_build_nanoseconds =
        get_nanoseconds_per_tuple_since(chained_build_start_time, options.tuple_count);
    const auto unchained_build_start_time = std::chrono::steady_clock::now();
    const UnchainedHashTable unchained_table{build_tuples};
    const double unchained_build_nanoseconds =
        get_nanoseconds_per_tuple_since(unchained_build_start_time, options.tuple_count);
    const bool robin_hood_is_measured = dse::count_most_frequent_key_tuples(build_tuples) <= kMaxRobinHoodKeyTupleCount;
    const auto robin_hood_build_start_time = std::chrono::steady_clock::now();
    // An empty table stands in where the build would take too long; it is never probed.
    const RobinHoodHashTable robin_hood_table{robin_hood_is_measured ? std::span<const BuildTuple>{build_tuples}
                                                                     : std::span<const BuildTuple>{}};
    const double robin_hood_build_nanoseconds =
        get_nanoseconds_per_tuple_since(robin_hood_build_start_time, options.tuple_count);

    for (const std::size_t probe_sweep_index :
         std::views::iota(std::size_t{0}, build_sweep_point.probe_sweep_points.size())) {
      const ProbeSweepPoint& probe_sweep_point = build_sweep_point.probe_sweep_points[probe_sweep_index];
      // One probe seed per sweep position, shared across build distributions, so that rows stay paired.
      const std::vector<JoinKey> requested_probe_keys = dse::generate_zipfian_probe_keys(
          {.distinct_build_key_count = build_sweep_point.distinct_key_count,
           .probe_count = options.probe_count,
           .hit_fraction = probe_sweep_point.hit_fraction,
           .zipf_exponent = probe_sweep_point.probe_zipf_exponent,
           .popularity_follows_build_frequency = probe_sweep_point.popularity_follows_build_frequency,
           .seed = options.seed + 1 + probe_sweep_index});
      const std::span<const JoinKey> probe_keys = limit_match_count(requested_probe_keys, unchained_table);

      const ProbeMeasurement chained_measurement =
          dse::measure_probes(probe_keys, options.repetition_count, counters,
                              [&chained_table](JoinKey probe_key) { return chained_table.count_matches(probe_key); });
      const ProbeMeasurement unchained_measurement = dse::measure_probes(
          probe_keys, options.repetition_count, counters,
          [&unchained_table](JoinKey probe_key) { return unchained_table.count_matches(probe_key); });
      const ProbeMeasurement unfiltered_unchained_measurement = dse::measure_probes(
          probe_keys, options.repetition_count, counters,
          [&unchained_table](JoinKey probe_key) { return unchained_table.count_matches_without_filter(probe_key); });

      write_row_prefix(std::cout, build_sweep_point, probe_sweep_point, probe_keys.size(), "chained");
      std::cout << chained_build_nanoseconds << ',';
      dse::write_csv_fields(std::cout, chained_measurement);
      std::cout << '\n';
      write_row_prefix(std::cout, build_sweep_point, probe_sweep_point, probe_keys.size(), "unchained");
      std::cout << unchained_build_nanoseconds << ',';
      dse::write_csv_fields(std::cout, unchained_measurement);
      std::cout << '\n';
      write_row_prefix(std::cout, build_sweep_point, probe_sweep_point, probe_keys.size(), "unchained_without_filter");
      std::cout << unchained_build_nanoseconds << ',';
      dse::write_csv_fields(std::cout, unfiltered_unchained_measurement);
      std::cout << '\n';
      bool robin_hood_agrees = true;
      if (robin_hood_is_measured) {
        const ProbeMeasurement robin_hood_measurement = dse::measure_probes(
            probe_keys, options.repetition_count, counters,
            [&robin_hood_table](JoinKey probe_key) { return robin_hood_table.count_matches(probe_key); });
        robin_hood_agrees = robin_hood_measurement.matches_per_probe == chained_measurement.matches_per_probe;
        write_row_prefix(std::cout, build_sweep_point, probe_sweep_point, probe_keys.size(), "robin_hood");
        std::cout << robin_hood_build_nanoseconds << ',';
        dse::write_csv_fields(std::cout, robin_hood_measurement);
        std::cout << '\n';
      }
      std::cout << std::flush;  // So that a long run shows its progress.

      // All measured variants must find the same partners; a difference is a bug, not a measurement.
      const double expected_matches_per_probe = chained_measurement.matches_per_probe;
      if (unchained_measurement.matches_per_probe != expected_matches_per_probe ||
          unfiltered_unchained_measurement.matches_per_probe != expected_matches_per_probe || !robin_hood_agrees) {
        std::cerr << "error: the tables disagree at workload " << build_sweep_point.workload << ", build Zipf exponent "
                  << build_sweep_point.build_zipf_exponent << ", probe Zipf exponent "
                  << probe_sweep_point.probe_zipf_exponent << ", aligned "
                  << (probe_sweep_point.popularity_follows_build_frequency ? "true" : "false") << ", hit fraction "
                  << probe_sweep_point.hit_fraction << ", heavy-key tuples " << build_sweep_point.heavy_key_tuple_count
                  << '\n';
        return 1;
      }
    }
  }
  return 0;
}
