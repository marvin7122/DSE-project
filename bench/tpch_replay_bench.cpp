// Replay one TPC-H-derived key trace (experiment 033): a build key column and a probe key column that
// `tools/dump_tpch_keys.sql` dumped from a generated TPC-H database, as raw little-endian `uint64_t` files.
// This is not a TPC-H benchmark run and its numbers are not TPC-H results; only two key columns are replayed
// through the three hash tables of this project, with the row number as payload.
//
// Unlike the generated workloads, the keys reach the hash function unchanged (small sequential integers in
// table-scan order, not the shuffled SplitMix64 output of `get_distinct_key`), so the run shows what the
// real probe order and the `hash64` high bits do to each table. The printed slot occupancy of the unchained
// table makes the second effect visible per trace.
//
// Output: one CSV row per table on standard output. Exit status 1 if the tables disagree on the match count
// or, when the optional third argument is given, if the count differs from it (the manifest count of
// `tools/dump_tpch_keys.sql`); exit status 2 on a wrong command line.

#include <algorithm>    // std::ranges::max, std::ranges::sort, std::ranges::unique
#include <bit>          // std::countr_zero, std::has_single_bit
#include <cassert>      // assert
#include <charconv>     // std::from_chars
#include <cmath>        // std::llround
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint64_t
#include <filesystem>   // std::filesystem::path
#include <iostream>     // std::cout, std::cerr, std::flush
#include <memory>       // std::to_address
#include <optional>     // std::optional
#include <ostream>      // std::ostream
#include <ranges>       // std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinKey
#include "key_hash.h"               // dse::compute_key_hash
#include "key_trace.h"              // dse::build_tuples_from_keys, dse::load_key_column, dse::KeyTraceLoadError
#include "perf_counters.h"          // dse::PerfCounterGroup
#include "probe_measurement.h"      // dse::measure_probes, dse::ProbeMeasurement
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable

namespace {

using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::KeyTraceLoadError;
using dse::PerfCounterGroup;
using dse::ProbeMeasurement;
using dse::RobinHoodHashTable;
using dse::UnchainedHashTable;

// The repetitions per table of which the median is reported; the same count as the default of
// `BenchmarkOptions`, so that the numbers are gathered like the figure benchmarks gather theirs.
constexpr std::size_t kRepetitionCount = 5;

// The command line this program accepts.
constexpr std::string_view kUsage = "usage: tpch_replay_bench <build_keys.u64> <probe_keys.u64> [expected_matches]";

// Represents how the build keys of one trace spread over the directory slots of the unchained table.
struct SlotOccupancy {
  std::size_t slot_count{};               // Number of directory slots of the unchained table.
  double mean_tuples_per_slot{};          // Build tuples per slot, averaged over all slots.
  std::size_t maximum_tuples_per_slot{};  // Build tuples of the fullest slot.
};

//______________________________________________________________________________________________________________________
// Return a text that names `load_error`, so that a rejected trace file is reported with its reason.
std::string_view describe_load_error(KeyTraceLoadError load_error) {
  switch (load_error) {
    case KeyTraceLoadError::kCannotOpen:
      return "the file does not exist or cannot be opened";
    case KeyTraceLoadError::kSizeNotMultipleOfKeySize:
      return "the file size is not a multiple of the 8 bytes of one key";
    case KeyTraceLoadError::kReadFailed:
      return "the file delivered fewer bytes than its size promised";
  }
  return "an unknown load error";
}

//______________________________________________________________________________________________________________________
// Return the decimal number that all of `text` spells, or `std::nullopt` if `text` is empty, has other
// characters, or does not fit into 64 bits, so that "12abc" is rejected instead of read as 12.
std::optional<std::uint64_t> parse_match_count(std::string_view text) {
  std::uint64_t parsed_value = 0;
  // `std::from_chars` is the interface that forces raw pointers: it takes a character range `[begin, end)`.
  const char* const text_end = std::to_address(text.end());
  const auto [parse_end, error_code] = std::from_chars(std::to_address(text.begin()), text_end, parsed_value);
  if (error_code != std::errc{} || parse_end != text_end) {
    return std::nullopt;
  }
  return parsed_value;
}

//______________________________________________________________________________________________________________________
// Return the number of different keys in `keys`, so that a trace row states the build side's key count next
// to its tuple count. The keys are sorted in a copy, because the trace order must stay untouched.
std::size_t count_distinct_keys(std::span<const JoinKey> keys) {
  // `sorted_key_bits[i]` = the i-th smallest key value of `keys`.
  std::vector<std::uint64_t> sorted_key_bits{};
  sorted_key_bits.reserve(keys.size());
  for (const JoinKey key : keys) {
    sorted_key_bits.push_back(key.bits);
  }
  std::ranges::sort(sorted_key_bits);
  const auto [duplicate_begin, duplicate_end] = std::ranges::unique(sorted_key_bits);
  sorted_key_bits.erase(duplicate_begin, duplicate_end);
  return sorted_key_bits.size();
}

//______________________________________________________________________________________________________________________
// Return the occupancy of the `slot_count` directory slots that the unchained table selects for
// `build_keys`, computed with the same rule as the table: the highest `log2(slot_count)` hash bits select
// the slot. The histogram is computed here, not read from the table, so that the table needs no test-only
// access to its directory for this number.
// Requires: `slot_count` is a power of two (`std::has_single_bit(slot_count)`).
SlotOccupancy compute_slot_occupancy(std::span<const JoinKey> build_keys, std::size_t slot_count) {
  assert(std::has_single_bit(slot_count) &&
         "compute_slot_occupancy() got a slot count that is not a power of two; get_slot_count() returns one.");
  const unsigned slot_shift = 64U - static_cast<unsigned>(std::countr_zero(slot_count));

  // `tuples_per_slot[s]` = the number of build keys whose hash selects slot `s`; 0 = an empty slot.
  std::vector<std::size_t> tuples_per_slot(slot_count, std::size_t{0});
  for (const JoinKey build_key : build_keys) {
    const std::size_t slot_index = dse::compute_key_hash(build_key).bits >> slot_shift;
    assert(slot_index < slot_count && "compute_slot_occupancy() computed a slot index outside the directory.");
    ++tuples_per_slot[slot_index];
  }
  return SlotOccupancy{.slot_count = slot_count,
                       .mean_tuples_per_slot = static_cast<double>(build_keys.size()) / static_cast<double>(slot_count),
                       .maximum_tuples_per_slot = std::ranges::max(tuples_per_slot)};
}

//______________________________________________________________________________________________________________________
// Return the total number of matches that `measurement` counted over `probe_count` probes, so that the
// tables are compared (and the manifest count is checked) as integers, not as per-probe averages.
std::size_t count_total_matches(const ProbeMeasurement& measurement, std::size_t probe_count) {
  return static_cast<std::size_t>(std::llround(measurement.matches_per_probe * static_cast<double>(probe_count)));
}

//______________________________________________________________________________________________________________________
// Write one CSV row for `table_name` to `output`, in the column order of the header that `main` prints.
void write_result_row(std::ostream& output, std::string_view table_name, std::size_t build_tuple_count,
                      std::size_t distinct_build_key_count, std::size_t probe_count, std::size_t match_count,
                      const ProbeMeasurement& measurement, const SlotOccupancy& slot_occupancy) {
  output << table_name << ',' << build_tuple_count << ',' << distinct_build_key_count << ',' << probe_count << ','
         << match_count << ',' << measurement.nanoseconds_per_probe << ',' << slot_occupancy.slot_count << ','
         << slot_occupancy.mean_tuples_per_slot << ',' << slot_occupancy.maximum_tuples_per_slot << '\n'
         << std::flush;  // So that a long run shows its progress.
}

}  // namespace

//______________________________________________________________________________________________________________________
// Load the two key columns, build all three tables, and print the measured probe cost of each one; return 1
// if a file cannot be loaded, the tables disagree, or an expected match count does not hold.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  if (arguments.size() < 2 || arguments.size() > 3) {
    std::cerr << kUsage << '\n';
    return 2;
  }
  std::optional<std::uint64_t> expected_match_count{};
  if (arguments.size() == 3) {
    expected_match_count = parse_match_count(arguments[2]);
    if (!expected_match_count.has_value()) {
      std::cerr << kUsage << '\n';
      return 2;
    }
  }

  // Loading and building are not timed: only the probe loops of `measure_probes` are.
  const auto build_keys = dse::load_key_column(std::filesystem::path{std::string{arguments[0]}});
  if (!build_keys.has_value()) {
    std::cerr << "error: cannot load the build key column '" << arguments[0]
              << "': " << describe_load_error(build_keys.error()) << '\n';
    return 1;
  }
  const auto probe_keys = dse::load_key_column(std::filesystem::path{std::string{arguments[1]}});
  if (!probe_keys.has_value()) {
    std::cerr << "error: cannot load the probe key column '" << arguments[1]
              << "': " << describe_load_error(probe_keys.error()) << '\n';
    return 1;
  }

  const std::vector<BuildTuple> build_tuples = dse::build_tuples_from_keys(*build_keys);
  const ChainedHashTable chained_table{build_tuples};
  const UnchainedHashTable unchained_table{build_tuples};
  const RobinHoodHashTable robin_hood_table{build_tuples};

  const std::size_t distinct_build_key_count = count_distinct_keys(*build_keys);
  const SlotOccupancy slot_occupancy = compute_slot_occupancy(*build_keys, unchained_table.get_slot_count());

  PerfCounterGroup counters{};
  if (!counters.has_counters()) {
    std::cerr << "warning: hardware counters unavailable (see /proc/sys/kernel/perf_event_paranoid); "
                 "the measured times do not depend on them\n";
  }

  // An empty probe column measures nothing, and `measure_probes` requires at least one probe key, so an
  // empty trace reports the zero measurement instead of calling it.
  const ProbeMeasurement chained_measurement =
      probe_keys->empty()
          ? ProbeMeasurement{}
          : dse::measure_probes(*probe_keys, kRepetitionCount, counters,
                                [&chained_table](JoinKey probe_key) { return chained_table.count_matches(probe_key); });
  const ProbeMeasurement unchained_measurement =
      probe_keys->empty()
          ? ProbeMeasurement{}
          : dse::measure_probes(*probe_keys, kRepetitionCount, counters, [&unchained_table](JoinKey probe_key) {
              return unchained_table.count_matches(probe_key);
            });
  const ProbeMeasurement robin_hood_measurement =
      probe_keys->empty()
          ? ProbeMeasurement{}
          : dse::measure_probes(*probe_keys, kRepetitionCount, counters, [&robin_hood_table](JoinKey probe_key) {
              return robin_hood_table.count_matches(probe_key);
            });

  const std::size_t chained_match_count = count_total_matches(chained_measurement, probe_keys->size());
  const std::size_t unchained_match_count = count_total_matches(unchained_measurement, probe_keys->size());
  const std::size_t robin_hood_match_count = count_total_matches(robin_hood_measurement, probe_keys->size());

  std::cout << "table,build_tuples,distinct_build_keys,probes,matches,ns_per_probe,unchained_slot_count,"
               "unchained_slot_occupancy_mean,unchained_slot_occupancy_max\n";
  write_result_row(std::cout, "chained", build_tuples.size(), distinct_build_key_count, probe_keys->size(),
                   chained_match_count, chained_measurement, slot_occupancy);
  write_result_row(std::cout, "unchained", build_tuples.size(), distinct_build_key_count, probe_keys->size(),
                   unchained_match_count, unchained_measurement, slot_occupancy);
  write_result_row(std::cout, "robin_hood", build_tuples.size(), distinct_build_key_count, probe_keys->size(),
                   robin_hood_match_count, robin_hood_measurement, slot_occupancy);

  // All three tables must find the same partners; a difference is a bug, not a measurement.
  if (unchained_match_count != chained_match_count || robin_hood_match_count != chained_match_count) {
    std::cerr << "error: the tables disagree on the match count (chained " << chained_match_count << ", unchained "
              << unchained_match_count << ", robin_hood " << robin_hood_match_count << ")\n";
    return 1;
  }
  if (expected_match_count.has_value() && chained_match_count != *expected_match_count) {
    std::cerr << "error: the tables found " << chained_match_count << " matches, but " << *expected_match_count
              << " were expected\n";
    return 1;
  }
  return 0;
}
