// Measure the probe loop of both key types with probe keys that are stored with 4 or 8 bytes (experiment 059).
// Output: one CSV row per table size, probe count, table and stored key width, with the median nanoseconds per probe.

#include <algorithm>  // std::ranges::shuffle, std::ranges::sort
#include <chrono>     // std::chrono::steady_clock
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint32_t, std::uint64_t
#include <cstdlib>    // std::exit
#include <iostream>   // std::cout, std::cerr
#include <random>     // std::mt19937_64, std::uniform_int_distribution
#include <span>       // std::span
#include <vector>     // std::vector

#include "join_tuple.h"            // dse::BuildTuple, dse::NarrowBuildTuple
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable

constexpr std::size_t kTotalProbeCount = 7'207'200;

//______________________________________________________________________________________
// Print the row of `table` for `probe_count` keys that are stored as `StoredKey`. Every repetition makes
// `kTotalProbeCount` probes, so a short list is read several times.
template <typename StoredKey, typename Table>
void print_row(const Table& table, std::uint32_t key_count, std::size_t probe_count) {
  using Key = Table::Key;
  std::mt19937_64 generator{42};
  std::uniform_int_distribution<std::uint32_t> keys{0, key_count - 1};
  std::vector<StoredKey> stored_keys{};
  stored_keys.reserve(probe_count);
  for (std::size_t index = 0; index < probe_count; ++index) {
    stored_keys.push_back(keys(generator));
  }
  std::vector<double> times{};
  for (int repetition = 0; repetition < 9; ++repetition) {
    std::size_t match_count = 0;
    const auto start_time = std::chrono::steady_clock::now();
    for (std::size_t pass = 0; pass < kTotalProbeCount / probe_count; ++pass) {
      for (const StoredKey stored_key : stored_keys) {
        match_count += table.count_matches(Key{static_cast<decltype(Key::bits)>(stored_key)});
      }
    }
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    if (match_count != kTotalProbeCount) {
      std::cerr << "error: wrong number of matches\n";
      std::exit(1);
    }
    times.push_back(duration.count() / static_cast<double>(kTotalProbeCount));
  }
  std::ranges::sort(times);
  std::cout << key_count << ',' << probe_count << ',' << 8 * sizeof(Key) << ',' << sizeof(StoredKey) << ',' << times[4]
            << '\n';
}

//______________________________________________________________________________________
// Print the rows of the table over `Tuple`.
template <typename Tuple>
void print_rows(std::uint32_t key_count) {
  using Table = dse::BasicUnchainedHashTable<Tuple>;
  std::mt19937_64 generator{42};
  std::vector<Tuple> build_tuples{};
  build_tuples.reserve(key_count);
  for (std::uint32_t index = 0; index < key_count; ++index) {
    build_tuples.push_back(Tuple{.key = typename Table::Key{index}, .payload = dse::Payload{index}});
  }
  std::ranges::shuffle(build_tuples, generator);
  const Table table{std::span<const Tuple>{build_tuples}};
  for (const std::size_t probe_count : {kTotalProbeCount, std::size_t{720'720}, std::size_t{18'018}}) {
    print_row<std::uint32_t>(table, key_count, probe_count);
    print_row<std::uint64_t>(table, key_count, probe_count);
  }
}

//______________________________________________________________________________________
// Print all rows.
int main() {
  std::cout << "build_tuples,probe_count,table_key_bits,stored_key_bytes,ns_per_probe\n";
  for (const std::uint32_t key_count : {180'180U, 360'360U, 720'720U}) {
    print_rows<dse::BuildTuple>(key_count);
    print_rows<dse::NarrowBuildTuple>(key_count);
  }
}
