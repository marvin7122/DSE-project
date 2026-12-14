#include "probe_measurement.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <algorithm>    // std::ranges::count
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint64_t
#include <ranges>       // std::views::iota
#include <sstream>      // std::ostringstream
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "perf_counters.h"  // dse::PerfCounterGroup

namespace {

using dse::JoinKey;
using dse::PerfCounterGroup;
using dse::PerfCounterReading;
using dse::ProbeMeasurement;
using ::testing::Gt;

//______________________________________________________________________________________
// Intent: the reported matches per probe are the mean of what `count_matches` returned, and the time is positive.
TEST(ProbeMeasurement, reportsMeanMatchesPerProbe) {
  std::vector<JoinKey> probe_keys{};
  for (const std::size_t key : std::views::iota(std::size_t{0}, std::size_t{1000})) {
    probe_keys.push_back(JoinKey{key});
  }
  PerfCounterGroup counters{};
  // Odd keys have 3 matches, even keys none: 1.5 matches per probe on average.
  const ProbeMeasurement measurement = dse::measure_probes(
      probe_keys, 3, counters, [](JoinKey probe_key) { return probe_key.bits % 2 == 1 ? std::size_t{3} : 0; });
  EXPECT_EQ(measurement.matches_per_probe, 1.5);
  EXPECT_THAT(measurement.nanoseconds_per_probe, Gt(0.0));
}

//______________________________________________________________________________________
// Intent: the CSV fields have as many columns as the CSV header names.
TEST(ProbeMeasurement, csvFieldsMatchHeader) {
  std::ostringstream fields{};
  dse::write_csv_fields(fields, ProbeMeasurement{});
  const auto comma_count = [](std::string_view text) { return std::ranges::count(text, ','); };
  EXPECT_EQ(comma_count(fields.str()), comma_count(dse::kProbeMeasurementCsvHeader));
}

//______________________________________________________________________________________
// Intent: when the kernel grants counters, a loop of known length counts at least as many instructions as it has
// iterations; when it does not, the readings are zero instead of garbage.
TEST(PerfCounterGroup, countsInstructionsOrReportsZeros) {
  PerfCounterGroup counters{};
  counters.start();
  volatile std::uint64_t loop_sum = 0;  // `volatile` keeps the compiler from folding the loop away.
  for (const std::size_t value : std::views::iota(std::size_t{0}, std::size_t{100'000})) {
    loop_sum = loop_sum + value;
  }
  const PerfCounterReading reading = counters.stop();

  if (!counters.has_counters()) {
    EXPECT_EQ(reading.instructions, 0);
    GTEST_SKIP() << "hardware counters unavailable on this machine";
  }
  EXPECT_THAT(reading.instructions, Gt(100'000));
  EXPECT_THAT(reading.cycles, Gt(0));
}

}  // namespace
