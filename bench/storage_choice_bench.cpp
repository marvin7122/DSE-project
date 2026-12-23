// Measure whether the storage that `choose_storage` selects is the faster one (experiment 044). Every row is one whole
// join: build the table and probe it, with one thread. It holds the time with linked tuples, with copied tuples, and
// with the automatic choice.
//
// The grid covers tuples of 32 to 256 bytes, 1 and 16 build tuples per key, hit fractions 0, 0.5 and 1, and 0.25 to 16
// probes per build tuple (at most 1 with 16 tuples per key, where the copy already pays off after less than one probe).
//
// Output: one CSV row per join on standard output, with nanoseconds per build tuple. An unknown argument such as
// `--help` prints the options.

#include <malloc.h>  // mallopt, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>    // std::ranges::sort, std::ranges::transform
#include <chrono>       // std::chrono::steady_clock
#include <cmath>        // std::llround
#include <cstddef>      // std::size_t
#include <exception>    // std::exception
#include <iostream>     // std::cout, std::cerr, std::flush
#include <limits>       // std::numeric_limits
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <stdexcept>    // std::runtime_error
#include <string_view>  // std::string_view
#include <utility>      // std::move
#include <vector>       // std::vector

#include "benchmark_options.h"     // dse::BenchmarkOptions
#include "chained_hash_table.h"    // dse::BasicChainedHashTable
#include "join_tuple.h"            // dse::SizedBuildTuple, dse::BuildTuple, dse::JoinKey
#include "storage_choice.h"        // dse::AutomaticStorageTable, dse::ProbeEstimate, dse::choose_storage
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable
#include "workload.h"              // dse::generate_build_tuples, dse::generate_probe_keys

namespace {

using dse::BenchmarkOptions;
using dse::BuildTuple;
using dse::JoinKey;

//______________________________________________________________________________________
// Return the median of `values`.
// Requires: `values` is not empty.
double compute_median(std::vector<double> values) {
  std::ranges::sort(values);
  return values.at(values.size() / 2);
}

//______________________________________________________________________________________
// Return the time of one call of `join` in nanoseconds; throw if it does not return `expected_match_count`.
template <typename Join>
double measure_join(std::size_t expected_match_count, Join join) {
  const auto start_time = std::chrono::steady_clock::now();
  const std::size_t match_count = join();
  const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
  if (match_count != expected_match_count) {
    throw std::runtime_error{"a join returned a wrong number of matches"};
  }
  return duration.count();
}

//______________________________________________________________________________________
// Print the row of one join over `build_tuples`, which hold `multiplicity` tuples per key.
template <std::size_t kByteCount>
void print_row(std::ostream& output, const BenchmarkOptions& options,
               std::span<const dse::SizedBuildTuple<kByteCount>> build_tuples, std::size_t multiplicity,
               double hit_fraction, double probes_per_build_tuple) {
  using Tuple = dse::SizedBuildTuple<kByteCount>;
  const auto tuple_count = static_cast<double>(build_tuples.size());
  const auto probe_count = static_cast<std::size_t>(std::llround(probes_per_build_tuple * tuple_count));
  const std::vector<JoinKey> probe_keys =
      dse::generate_probe_keys({.distinct_build_key_count = build_tuples.size() / multiplicity,
                                .probe_count = probe_count,
                                .hit_fraction = hit_fraction,
                                .seed = options.seed + 1});
  const std::size_t expected_match_count =
      static_cast<std::size_t>(std::llround(hit_fraction * static_cast<double>(probe_count))) * multiplicity;
  const auto estimate = dse::ProbeEstimate::create({.probes_per_build_tuple = probes_per_build_tuple,
                                                    .hit_fraction = hit_fraction,
                                                    .matches_per_hit = static_cast<double>(multiplicity)});
  if (!estimate.has_value()) {
    throw std::runtime_error{"the grid holds an illegal estimate"};
  }
  const auto count_all_matches = [&probe_keys](const auto& table) {
    std::size_t match_count = 0;
    for (const JoinKey probe_key : probe_keys) {
      match_count += table.count_matches(probe_key);
    }
    return match_count;
  };

  // Every variant runs all its repetitions in a row, after one repetition that is not kept. The allocator then hands a
  // build the memory that the same variant released before. If the variants alternated, each would get the memory of
  // another one.
  const auto measure_variant = [&](auto join) {
    std::vector<double> times{};
    for (const std::size_t run_index : std::views::iota(std::size_t{0}, options.repetition_count + 1)) {
      const double time = measure_join(expected_match_count, join);
      if (run_index > 0) {
        times.push_back(time / tuple_count);
      }
    }
    return compute_median(std::move(times));
  };
  const double linked_time =
      measure_variant([&] { return count_all_matches(dse::BasicChainedHashTable<Tuple>{build_tuples}); });
  const double copied_time =
      measure_variant([&] { return count_all_matches(dse::BasicUnchainedHashTable<Tuple>{build_tuples}); });
  const double automatic_time = measure_variant(
      [&] { return dse::AutomaticStorageTable<kByteCount>{build_tuples, *estimate}.visit_table(count_all_matches); });
  const bool copies = dse::choose_storage<kByteCount>(*estimate) == dse::StorageChoice::kCopied;
  output << kByteCount << ',' << multiplicity << ',' << hit_fraction << ',' << probes_per_build_tuple << ','
         << linked_time << ',' << copied_time << ',' << automatic_time << ',' << (copies ? "copied" : "linked") << '\n'
         << std::flush;
}

//______________________________________________________________________________________
// Print all rows of one tuple size.
template <std::size_t kByteCount>
void print_rows(std::ostream& output, const BenchmarkOptions& options) {
  for (const std::size_t multiplicity : {std::size_t{1}, std::size_t{16}}) {
    const std::vector<BuildTuple> small_tuples = dse::generate_build_tuples(
        {.tuple_count = options.tuple_count, .multiplicity = multiplicity, .seed = options.seed});
    std::vector<dse::SizedBuildTuple<kByteCount>> build_tuples(small_tuples.size());
    std::ranges::transform(small_tuples, build_tuples.begin(), [](const BuildTuple& small_tuple) {
      return dse::SizedBuildTuple<kByteCount>{
          .key = small_tuple.key, .payload = small_tuple.payload, .carried_columns = {}};
    });
    const std::vector<double> probe_ratios =
        multiplicity == 1 ? std::vector<double>{0.25, 1.0, 4.0, 16.0} : std::vector<double>{0.25, 1.0};
    for (const double hit_fraction : {0.0, 0.5, 1.0}) {
      for (const double probes_per_build_tuple : probe_ratios) {
        print_row<kByteCount>(output, options, build_tuples, multiplicity, hit_fraction, probes_per_build_tuple);
      }
    }
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a join returns a wrong result, 2 on invalid options.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << "; --probes has no effect\n";
    return 2;
  }
  // All builds reuse memory that the process already holds, as in `build_throughput_bench`.
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
  try {
    std::cout << "tuple_bytes,multiplicity,hit_fraction,probes_per_build_tuple,linked_ns,copied_ns,automatic_ns,"
                 "chosen_storage\n";
    print_rows<32>(std::cout, *parsed_options);
    print_rows<64>(std::cout, *parsed_options);
    print_rows<128>(std::cout, *parsed_options);
    print_rows<256>(std::cout, *parsed_options);
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
