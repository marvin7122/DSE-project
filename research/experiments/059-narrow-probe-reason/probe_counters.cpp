// Count the hardware events of the probe loop of `narrow_key_bench` for 64-bit and 32-bit keys (experiment 059).
// Output: one CSV row per key distribution, order and key type, with events per probe, the median of 9 repetitions.

#include <algorithm>  // std::ranges::shuffle, std::ranges::sort
#include <array>      // std::array
#include <chrono>     // std::chrono::steady_clock
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint32_t
#include <iostream>   // std::cout
#include <random>     // std::mt19937_64, std::uniform_int_distribution
#include <span>       // std::span
#include <vector>     // std::vector

#include "join_tuple.h"            // dse::BuildTuple, dse::NarrowBuildTuple
#include "key_hash.h"              // dse::compute_key_hash
#include "perf_counters.h"         // dse::PerfCounterGroup
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable

constexpr std::uint32_t kKeyCount = 720'720;
constexpr std::size_t kProbeCount = 7'207'200;

//______________________________________________________________________________________
// Return key `key_index` of the scattered or the dense distribution, as in `narrow_key_bench`.
std::uint32_t get_key(bool is_scattered, std::uint32_t key) {
  if (!is_scattered) {
    return key;
  }
  key = (key ^ (key >> 16U)) * 0x85EB'CA6BU;
  key = (key ^ (key >> 13U)) * 0xC2B2'AE35U;
  return key ^ (key >> 16U);
}

//______________________________________________________________________________________
// Print the row of the table over `Tuple`.
template <typename Tuple>
void print_row(bool is_scattered, const char* order) {
  using Table = dse::BasicUnchainedHashTable<Tuple>;
  using Key = Table::Key;
  std::mt19937_64 generator{42};
  std::vector<Tuple> build_tuples{};
  build_tuples.reserve(kKeyCount);
  for (std::uint32_t index = 0; index < kKeyCount; ++index) {
    build_tuples.push_back(Tuple{.key = Key{get_key(is_scattered, index)}, .payload = dse::Payload{index}});
  }
  std::ranges::shuffle(build_tuples, generator);
  const Table table{std::span<const Tuple>{build_tuples}};
  std::uniform_int_distribution<std::uint32_t> key_indices{0, kKeyCount - 1};
  std::vector<Key> probe_keys{};
  probe_keys.reserve(kProbeCount);
  for (std::size_t index = 0; index < kProbeCount; ++index) {
    probe_keys.push_back(Key{get_key(is_scattered, key_indices(generator))});
  }

  const auto get_slot = [&table](Key key) {
    return dse::compute_key_hash(key).bits / ((~std::uint64_t{0} / table.get_slot_count()) + 1);
  };
  std::vector<std::uint32_t> slot_sizes(table.get_slot_count());
  for (const Tuple& tuple : build_tuples) {
    ++slot_sizes[get_slot(tuple.key)];
  }
  std::size_t crowded_probe_count = 0;
  for (const Key key : probe_keys) {
    crowded_probe_count += slot_sizes[get_slot(key)] > 2 ? 1 : 0;
  }

  dse::PerfCounterGroup counters{};
  std::array<std::vector<double>, 6> samples{};
  for (int repetition = 0; repetition < 9; ++repetition) {
    std::size_t match_count = 0;
    counters.start();
    const auto start_time = std::chrono::steady_clock::now();
    for (const Key key : probe_keys) {
      match_count += table.count_matches(key);
    }
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    const dse::PerfCounterReading reading = counters.stop();
    if (match_count != kProbeCount) {
      std::cerr << "error: wrong number of matches\n";
      std::exit(1);
    }
    const std::array<double, 6> values{duration.count(),
                                       static_cast<double>(reading.cycles),
                                       static_cast<double>(reading.instructions),
                                       static_cast<double>(reading.branch_misses),
                                       static_cast<double>(reading.level1_data_misses),
                                       static_cast<double>(reading.last_level_misses)};
    for (std::size_t event = 0; event < values.size(); ++event) {
      samples[event].push_back(values[event] / static_cast<double>(kProbeCount));
    }
  }
  std::cout << (is_scattered ? "scattered" : "dense") << ',' << order << ',' << 8 * sizeof(Key) << ','
            << static_cast<double>(crowded_probe_count) / static_cast<double>(kProbeCount);
  for (std::vector<double>& event_samples : samples) {
    std::ranges::sort(event_samples);
    std::cout << ',' << event_samples[4];
  }
  std::cout << '\n';
}

//______________________________________________________________________________________
// Print all rows.
int main() {
  std::cout
      << "keys,order,key_bits,probes_in_crowded_slots,ns,cycles,instructions,branch_misses,l1_misses,llc_misses\n";
  for (const bool is_scattered : {false, true}) {
    print_row<dse::BuildTuple>(is_scattered, "wide_first");
    print_row<dse::NarrowBuildTuple>(is_scattered, "wide_first");
    print_row<dse::NarrowBuildTuple>(is_scattered, "narrow_first");
    print_row<dse::BuildTuple>(is_scattered, "narrow_first");
  }
}
