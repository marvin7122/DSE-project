// Measure the time per lookup at several table sizes, from inside the CPU caches to far outside them.

#include <cassert>        // assert
#include <chrono>         // std::chrono::steady_clock
#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint64_t
#include <iostream>       // std::cout
#include <random>         // std::mt19937_64
#include <unordered_map>  // std::unordered_multimap
#include <vector>         // std::vector

#include "chained_hash_table.h"  // dse::ChainedHashTable
#include "join_tuple.h"          // dse::BuildTuple, dse::JoinKey, dse::Payload

namespace {

using dse::BuildTuple;
using dse::ChainedHashTable;
using dse::JoinKey;
using dse::Payload;

//______________________________________________________________________________________
// Return the mean time in nanoseconds of one call of `count_matches`, and add the matches found to `match_count`.
// Requires: `probe_keys` is not empty.
template <typename CountMatches>
double measure_nanoseconds_per_lookup(const std::vector<std::uint64_t>& probe_keys, CountMatches count_matches,
                                      std::size_t& match_count) {
  assert(!probe_keys.empty() && "measure_nanoseconds_per_lookup() needs at least one probe key to average over.");

  const auto start_time = std::chrono::steady_clock::now();
  for (const std::uint64_t key : probe_keys) {
    match_count += count_matches(key);
  }
  const std::chrono::duration<double, std::nano> elapsed_time = std::chrono::steady_clock::now() - start_time;

  return elapsed_time.count() / static_cast<double>(probe_keys.size());
}

}  // namespace

//______________________________________________________________________________________
// Print one line per table size with the time per lookup of both tables.
int main() {
  constexpr std::size_t kProbeCount = std::size_t{1} << 20;

  std::cout << "tuples,multimap_ns,multimap_matches,chained_ns,chained_matches\n";
  for (const std::size_t tuple_count :
       {std::size_t{1} << 10, std::size_t{1} << 14, std::size_t{1} << 18, std::size_t{1} << 22}) {
    std::mt19937_64 random_generator{1};  // Fixed seed, so that every run measures the same keys.
    std::unordered_multimap<std::uint64_t, std::uint64_t> multimap{};
    multimap.reserve(tuple_count);

    // Build both tables with the same random keys. Consecutive keys would spread over the buckets without collisions.
    std::vector<std::uint64_t> build_keys(tuple_count);
    std::vector<BuildTuple> build_tuples{};
    build_tuples.reserve(tuple_count);
    for (std::uint64_t& key : build_keys) {
      key = random_generator();
      build_tuples.push_back(BuildTuple{.key = JoinKey{key}, .payload = Payload{key}});
      multimap.emplace(key, key);
    }
    const ChainedHashTable chained_table{build_tuples};

    // Draw the probe keys before the measurement; every probe key is present in the tables.
    std::vector<std::uint64_t> probe_keys(kProbeCount);
    for (std::uint64_t& key : probe_keys) {
      key = build_keys[random_generator() % tuple_count];
    }

    std::size_t multimap_match_count = 0;
    const double multimap_nanoseconds = measure_nanoseconds_per_lookup(
        probe_keys, [&multimap](std::uint64_t key) { return multimap.count(key); }, multimap_match_count);

    std::size_t chained_match_count = 0;
    const double chained_nanoseconds = measure_nanoseconds_per_lookup(
        probe_keys, [&chained_table](std::uint64_t key) { return chained_table.count_matches(JoinKey{key}); },
        chained_match_count);

    std::cout << tuple_count << ',' << multimap_nanoseconds << ',' << multimap_match_count << ',' << chained_nanoseconds
              << ',' << chained_match_count << '\n';
  }
}
