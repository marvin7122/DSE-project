// E103, worst case: the time of a probe with an absent key next to the largest set of keys with equal hashes that the
// bucket table still accepts. Built against the `src` directory of the baseline and of the variant.

#include <algorithm>  // std::ranges::sort
#include <array>      // std::array
#include <chrono>     // std::chrono::steady_clock
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint32_t, std::uint64_t
#include <iomanip>    // std::setprecision
#include <iostream>   // std::cout
#include <optional>   // std::optional
#include <ranges>     // std::views::iota
#include <span>       // std::span
#include <vector>     // std::vector

#include "bucket_table.h"
#include "join_tuple.h"
#include "key_hash.h"
#include "partition_count.h"
#include "partitioned_build_side.h"
#include "worker_team.h"

namespace {

using Tuple = dse::SizedBuildTuple<16>;
using Table = dse::BasicBucketTable<Tuple>;

constexpr dse::JoinKey kAbsentKey{1};

//______________________________________________________________________________________
// Return keys with the hash of the key 0: a CRC is linear, so shifted copies of its polynomial keep the digest.
std::vector<dse::JoinKey> make_keys_with_equal_hashes() {
  constexpr std::uint64_t kReflectedPolynomial = (std::uint64_t{0x82F6'3B78} << 1U) | 1U;
  constexpr unsigned kShiftCount = 20;
  const dse::KeyHash first_hash = dse::compute_key_hash(dse::JoinKey{0});
  std::vector<dse::JoinKey> keys{};
  for (const std::uint64_t factor : std::views::iota(std::uint64_t{0}, std::uint64_t{1} << kShiftCount)) {
    dse::JoinKey key{0};
    for (const unsigned bit : std::views::iota(0U, kShiftCount)) {
      key.bits ^= ((factor >> bit) & 1U) != 0 ? kReflectedPolynomial << bit : 0;
    }
    if (dse::compute_key_hash(key).bits == first_hash.bits && key.bits != kAbsentKey.bits) {
      keys.push_back(key);
    }
  }
  return keys;
}

//______________________________________________________________________________________
// Return the table over one tuple for each of `keys`, or nothing if the table refuses them.
std::optional<Table> try_build(std::span<const dse::JoinKey> keys) {
  std::vector<Tuple> tuples(keys.size());
  for (const std::size_t index : std::views::iota(std::size_t{0}, keys.size())) {
    tuples[index].key = keys[index];
  }
  dse::WorkerTeam team{1};
  const dse::BasicPartitionedBuildSide<Tuple> build_side{std::span<const Tuple>{tuples},
                                                         dse::PartitionCount::round_up(1), team};
  return Table::try_build(build_side, kAbsentKey, dse::DuplicateKeys::kRefuse, team);
}

//______________________________________________________________________________________
// Return the median time in nanoseconds of one probe with a key of `probe_keys` in `table`, over 9 measurements.
double measure_probe(const Table& table, std::span<const dse::JoinKey> probe_keys) {
  constexpr std::size_t kRoundCount = 9;
  constexpr std::size_t kPassCount = 200;
  std::vector<std::uint32_t> matched_indices(probe_keys.size());
  std::vector<std::uint64_t> matched_values(probe_keys.size());
  std::array<double, kRoundCount> times{};
  std::size_t match_count = 0;
  for (double& time : times) {
    const auto start = std::chrono::steady_clock::now();
    for ([[maybe_unused]] const std::size_t pass : std::views::iota(std::size_t{0}, kPassCount)) {
      match_count += table.find_unique_matches(
          probe_keys.size(), [probe_keys](std::size_t index) { return probe_keys[index]; }, matched_indices,
          std::array<std::span<std::uint64_t>, 1>{std::span<std::uint64_t>{matched_values}});
    }
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start;
    time = duration.count() / static_cast<double>(kPassCount * probe_keys.size());
  }
  std::ranges::sort(times);
  // A match would mean that the keys are not absent: report a time that cannot be.
  return match_count == 0 ? times[kRoundCount / 2] : -1.0;
}

}  // namespace

//______________________________________________________________________________________
int main() {
  const std::vector<dse::JoinKey> keys = make_keys_with_equal_hashes();
  // Binary search for the largest number of these keys that the table accepts.
  std::size_t accepted_count = 1;
  std::size_t refused_count = 5'000;
  while (refused_count - accepted_count > 1) {
    const std::size_t middle = accepted_count + ((refused_count - accepted_count) / 2);
    (try_build(std::span{keys}.first(middle)).has_value() ? accepted_count : refused_count) = middle;
  }
  constexpr std::size_t kProbeCount = 1'024;
  if (keys.size() < 5'000 + kProbeCount) {
    std::cout << "error: only " << keys.size() << " keys with equal hashes\n";
    return 1;
  }
  const std::optional<Table> table = try_build(std::span{keys}.first(accepted_count));
  if (!table.has_value()) {
    return 1;
  }
  // Absent keys with the same hash read the whole chain; other absent keys start anywhere.
  const std::span<const dse::JoinKey> equal_hash_absent_keys = std::span{keys}.subspan(5'000, kProbeCount);
  std::vector<dse::JoinKey> other_absent_keys{};
  for (const std::uint64_t number : std::views::iota(std::uint64_t{1}, std::uint64_t{kProbeCount + 1})) {
    other_absent_keys.push_back(dse::JoinKey{number * 0x9e37'79b9'7f4a'7c16});
  }
  std::cout << std::fixed << std::setprecision(1) << "largest accepted set of keys with equal hashes: " << accepted_count
            << "\nns per probe, absent key with the same hash: " << measure_probe(*table, equal_hash_absent_keys)
            << "\nns per probe, other absent keys: " << measure_probe(*table, other_absent_keys) << '\n';
  return 0;
}
