#ifndef DSE_PROBE_MEASUREMENT_H
#define DSE_PROBE_MEASUREMENT_H

#include <algorithm>    // std::ranges::sort
#include <cassert>      // assert
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <ostream>      // std::ostream
#include <ranges>       // std::views::iota
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "join_tuple.h"     // dse::JoinKey
#include "perf_counters.h"  // dse::PerfCounterGroup, dse::PerfCounterReading

namespace dse {

// Represents the cost of one probe, averaged over all probes of the median repetition of a measurement.
struct ProbeMeasurement {
  double nanoseconds_per_probe{};         // Wall-clock time per probe.
  double matches_per_probe{};             // Join partners found per probe; also proves that the probes ran.
  double cycles_per_probe{};              // `cycles` per probe; 0 when the counters are unavailable.
  double instructions_per_probe{};        // `instructions` per probe.
  double branch_misses_per_probe{};       // `branch-misses` per probe.
  double last_level_misses_per_probe{};   // `cache-misses` per probe.
  double level1_data_misses_per_probe{};  // `L1-dcache-load-misses` per probe.
};

// The CSV column names that `write_csv_fields` fills, in the same order.
inline constexpr std::string_view kProbeMeasurementCsvHeader =
    "ns_per_probe,matches_per_probe,cycles_per_probe,instructions_per_probe,branch_misses_per_probe,"
    "llc_misses_per_probe,l1d_misses_per_probe";

//______________________________________________________________________________________
// Write the fields of `measurement` as comma-separated values without a line break, so that a benchmark can prepend
// its own parameter columns.
void write_csv_fields(std::ostream& output, const ProbeMeasurement& measurement);

//______________________________________________________________________________________
// Return the per-probe cost of calling `count_matches` once per key of `probe_keys`, as the repetition with the
// median time out of `repetition_count` repetitions, so that one slow repetition (an interrupt, a page fault on the
// first touch) does not distort the result. The paper reports the median of 10 runs as well.
//
// `count_matches(JoinKey)` must return the number of matches as `std::size_t`. The match total is accumulated and
// returned, so that the compiler cannot drop probes whose results are otherwise unused.
// Requires: `probe_keys` is not empty and `repetition_count >= 1`.
template <typename CountMatches>
ProbeMeasurement measure_probes(std::span<const JoinKey> probe_keys, std::size_t repetition_count,
                                PerfCounterGroup& counters, CountMatches count_matches) {
  assert(!probe_keys.empty() && "measure_probes() needs at least one probe key to average over.");
  assert(repetition_count >= 1 && "measure_probes() needs at least one repetition.");

  // Represents the raw result of one repetition.
  struct RepetitionResult {
    double elapsed_nanoseconds{};          // Wall-clock time of all probes.
    std::size_t match_count{};             // Sum of all match counts.
    PerfCounterReading counter_reading{};  // Hardware events of all probes.
  };

  std::vector<RepetitionResult> repetition_results{};
  repetition_results.reserve(repetition_count);
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    std::size_t match_count = 0;
    counters.start();
    const auto start_time = std::chrono::steady_clock::now();
    for (const JoinKey probe_key : probe_keys) {
      match_count += count_matches(probe_key);
    }
    const auto end_time = std::chrono::steady_clock::now();
    const PerfCounterReading counter_reading = counters.stop();

    const std::chrono::duration<double, std::nano> elapsed_time = end_time - start_time;
    repetition_results.push_back(RepetitionResult{
        .elapsed_nanoseconds = elapsed_time.count(), .match_count = match_count, .counter_reading = counter_reading});
  }

  // The median repetition by time; for an even count, the upper of the two middle repetitions.
  std::ranges::sort(repetition_results, {}, &RepetitionResult::elapsed_nanoseconds);
  const RepetitionResult& median_result = repetition_results[repetition_results.size() / 2];

  const auto probe_count = static_cast<double>(probe_keys.size());
  const PerfCounterReading& median_reading = median_result.counter_reading;
  return ProbeMeasurement{
      .nanoseconds_per_probe = median_result.elapsed_nanoseconds / probe_count,
      .matches_per_probe = static_cast<double>(median_result.match_count) / probe_count,
      .cycles_per_probe = static_cast<double>(median_reading.cycles) / probe_count,
      .instructions_per_probe = static_cast<double>(median_reading.instructions) / probe_count,
      .branch_misses_per_probe = static_cast<double>(median_reading.branch_misses) / probe_count,
      .last_level_misses_per_probe = static_cast<double>(median_reading.last_level_misses) / probe_count,
      .level1_data_misses_per_probe = static_cast<double>(median_reading.level1_data_misses) / probe_count,
  };
}

}  // namespace dse

#endif  // DSE_PROBE_MEASUREMENT_H
