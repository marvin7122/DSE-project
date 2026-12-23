// Compare the unchained table with 32-bit keys and with 64-bit keys (experiment 043). Both tables hold the same key
// values in tuples of the same size, so only the hash function and the key comparison differ.
//
// Dense keys are the numbers from 0 on, like the row identifiers of a table; experiment 014 found that more absent
// dense keys pass the Bloom filter with the 32-bit hash. Scattered keys are a permutation of the 32-bit numbers. Build
// tuples and probe keys are in random order, with one tuple per key.
//
// Output: CSV rows `keys,key_bits,measurement,value` on standard output: nanoseconds per build tuple or per probe, and
// for `filter_pass` the share of absent keys that pass the filter. An unknown argument such as `--help` prints the
// options.

#include <malloc.h>  // mallopt, M_MMAP_MAX, M_TRIM_THRESHOLD

#include <algorithm>    // std::ranges::sort, std::ranges::shuffle, std::ranges::count_if
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint32_t, std::uint8_t
#include <exception>    // std::exception
#include <iostream>     // std::cout, std::cerr, std::flush
#include <limits>       // std::numeric_limits
#include <random>       // std::mt19937_64, std::uniform_int_distribution
#include <ranges>       // std::views::iota, std::views::drop, std::ranges::to
#include <span>         // std::span
#include <stdexcept>    // std::runtime_error
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"     // dse::BenchmarkOptions
#include "join_tuple.h"            // dse::BuildTuple, dse::NarrowBuildTuple, dse::Payload
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable

namespace {

using dse::BenchmarkOptions;

// Represents which 32-bit numbers serve as keys.
enum class KeyDistribution : std::uint8_t {
  kDense,      // The key with index `i` is `i`.
  kScattered,  // The keys are spread over all 32-bit numbers.
};

//______________________________________________________________________________________
// Return the key with index `key_index`. Different indices give different keys, because every step is invertible.
std::uint32_t get_key(KeyDistribution distribution, std::uint32_t key_index) {
  if (distribution == KeyDistribution::kDense) {
    return key_index;
  }
  // The finalizer of MurmurHash3 for 32 bits.
  std::uint32_t key = key_index;
  key = (key ^ (key >> 16U)) * 0x85EB'CA6BU;
  key = (key ^ (key >> 13U)) * 0xC2B2'AE35U;
  return key ^ (key >> 16U);
}

//______________________________________________________________________________________
// Return the median time in nanoseconds of the repetitions of `run`, after one unmeasured call. `run` returns its
// result, whose release is not measured.
template <typename Run>
double measure(const BenchmarkOptions& options, Run run) {
  std::vector<double> nanoseconds{};
  for (const std::size_t run_index : std::views::iota(std::size_t{0}, options.repetition_count + 1)) {
    const auto start_time = std::chrono::steady_clock::now();
    [[maybe_unused]] const auto result = run();
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    if (run_index > 0) {
      nanoseconds.push_back(duration.count());
    }
  }
  std::ranges::sort(nanoseconds);
  return nanoseconds[nanoseconds.size() / 2];
}

//______________________________________________________________________________________
// Print all measurements of one key type; throw if a probe returns a wrong number of matches.
// Requires: twice the tuple count of `options` fits into 32 bits.
template <typename Tuple>
void print_rows(std::ostream& output, const BenchmarkOptions& options, KeyDistribution distribution) {
  using Table = dse::BasicUnchainedHashTable<Tuple>;
  using Key = Table::Key;
  const auto print_row = [&](std::string_view measurement, double value) {
    output << (distribution == KeyDistribution::kDense ? "dense" : "scattered") << ',' << 8 * sizeof(Key) << ','
           << measurement << ',' << value << '\n'
           << std::flush;
  };
  const auto key_count = static_cast<std::uint32_t>(options.tuple_count);
  std::mt19937_64 generator{options.seed};

  std::vector<Tuple> build_tuples{};
  build_tuples.reserve(options.tuple_count);
  for (const std::uint32_t key_index : std::views::iota(std::uint32_t{0}, key_count)) {
    build_tuples.push_back(
        Tuple{.key = Key{get_key(distribution, key_index)}, .payload = dse::Payload{key_index}, .carried_columns = {}});
  }
  std::ranges::shuffle(build_tuples, generator);
  const std::span<const Tuple> build_side{build_tuples};
  print_row("build", measure(options, [&] { return Table{build_side}; }) / static_cast<double>(options.tuple_count));

  const Table table{build_side};
  const auto probe_count = static_cast<double>(options.probe_count);
  const auto measure_probes = [&](bool keys_have_match) {
    // Absent keys have the indices behind the build keys.
    const std::uint32_t first_index = keys_have_match ? 0 : key_count;
    std::uniform_int_distribution<std::uint32_t> key_indices{first_index, first_index + key_count - 1};
    std::vector<Key> probe_keys{};
    probe_keys.reserve(options.probe_count);
    for ([[maybe_unused]] const std::size_t probe_index : std::views::iota(std::size_t{0}, options.probe_count)) {
      probe_keys.push_back(Key{get_key(distribution, key_indices(generator))});
    }
    const std::size_t expected_count = keys_have_match ? probe_keys.size() : 0;
    const auto check = [expected_count](std::size_t match_count) {
      if (match_count != expected_count) {
        throw std::runtime_error{"a table returned a wrong number of matches"};
      }
      return match_count;
    };
    print_row(keys_have_match ? "probe_hit" : "probe_miss", measure(options, [&] {
                                                              std::size_t match_count = 0;
                                                              for (const Key key : probe_keys) {
                                                                match_count += table.count_matches(key);
                                                              }
                                                              return check(match_count);
                                                            }) / probe_count);
    std::vector<std::size_t> match_counts(probe_keys.size());
    print_row(keys_have_match ? "batched_hit" : "batched_miss", measure(options, [&] {
                                                                  table.count_matches_batched(probe_keys, match_counts);
                                                                  return match_counts.back();
                                                                }) / probe_count);
    if (!keys_have_match) {
      const auto passed_count =
          std::ranges::count_if(probe_keys, [&table](const Key& key) { return table.could_contain(key); });
      print_row("filter_pass", static_cast<double>(passed_count) / probe_count);
    }
  };
  measure_probes(true);
  measure_probes(false);
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a table returns a wrong result, 2 on invalid options.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value() || parsed_options->tuple_count > std::numeric_limits<std::uint32_t>::max() / 2) {
    std::cerr << BenchmarkOptions::kUsage << "; at most 2147483647 tuples\n";
    return 2;
  }
  // All builds reuse memory that the process already holds, as in `build_throughput_bench`.
  mallopt(M_MMAP_MAX, 0);
  mallopt(M_TRIM_THRESHOLD, std::numeric_limits<int>::max());
  try {
    std::cout << "keys,key_bits,measurement,value\n";
    for (const KeyDistribution distribution : {KeyDistribution::kDense, KeyDistribution::kScattered}) {
      print_rows<dse::BuildTuple>(std::cout, *parsed_options, distribution);
      print_rows<dse::NarrowBuildTuple>(std::cout, *parsed_options, distribution);
    }
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
