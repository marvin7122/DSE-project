// Compare the two hash functions of Figure 8 in Birler et al. on 32-bit keys: what one hash costs, and how well the
// Bloom filters of a directory work with it.
//
// The filter quality is the share of absent keys that pass the filter of their slot, in a directory that is filled like
// the one of the unchained table. It depends on both halves of a hash: the high bits select the slot, the low bits the
// tag. A hash function whose halves depend on each other too closely lets more absent keys pass.
//
// Output: one CSV row per key set and hash function on standard output; an unknown argument such as `--help` prints the
// options.

#include <algorithm>    // std::ranges::sort, std::ranges::count_if
#include <bit>          // std::bit_ceil, std::countr_zero
#include <chrono>       // std::chrono::steady_clock
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint16_t, std::uint32_t, std::uint64_t
#include <iostream>     // std::cout, std::cerr
#include <ranges>       // std::views::iota, std::views::drop, std::views::transform, std::ranges::to
#include <span>         // std::span
#include <string_view>  // std::string_view
#include <vector>       // std::vector

#include "benchmark_options.h"  // dse::BenchmarkOptions
#include "bloom_tag.h"          // dse::BloomTag, dse::kBloomTagTable
#include "join_tuple.h"         // dse::JoinKey, dse::NarrowJoinKey
#include "key_hash.h"           // dse::KeyHash, dse::compute_key_hash

namespace {

using dse::BenchmarkOptions;
using dse::BloomTag;
using dse::JoinKey;
using dse::KeyHash;
using dse::NarrowJoinKey;

// Represents a set of 32-bit keys, split into the keys of the build side and keys that the build side lacks.
struct KeySet {
  std::string_view name;                       // The value of the CSV column `keys`.
  std::span<const std::uint32_t> build_keys;   // The keys that fill the directory.
  std::span<const std::uint32_t> absent_keys;  // The keys that probe it.
};

// Represents the properties of one hash function on one key set.
struct HashQuality {
  double nanoseconds_per_hash{};  // The median time of one hash.
  double false_positive_share{};  // The share of absent keys that pass the filter of their slot.
  std::uint64_t combined_bits{};  // All hashes combined, so that the compiler cannot drop the timed loop.
};

//______________________________________________________________________________________
// Return the median time of one call of `hash_key` and the combined hashes.
template <typename HashKey>
HashQuality measure_cost(std::span<const std::uint32_t> keys, std::size_t repetition_count, HashKey hash_key) {
  std::vector<double> nanoseconds_per_hash{};
  std::uint64_t combined_bits = 0;
  for ([[maybe_unused]] const std::size_t repetition_index : std::views::iota(std::size_t{0}, repetition_count)) {
    const auto start_time = std::chrono::steady_clock::now();
    for (const std::uint32_t key : keys) {
      combined_bits ^= hash_key(key).bits;
    }
    const std::chrono::duration<double, std::nano> duration = std::chrono::steady_clock::now() - start_time;
    nanoseconds_per_hash.push_back(duration.count() / static_cast<double>(keys.size()));
  }
  std::ranges::sort(nanoseconds_per_hash);
  return HashQuality{.nanoseconds_per_hash = nanoseconds_per_hash[nanoseconds_per_hash.size() / 2],
                     .combined_bits = combined_bits};
}

//______________________________________________________________________________________
// Return the share of absent keys that pass the filter of their slot. The directory has as many slots as the one of the
// unchained table: 1.125 times the number of build keys, rounded up to a power of two.
template <typename HashKey>
double measure_false_positive_share(const KeySet& key_set, HashKey hash_key) {
  const std::size_t slot_count = std::bit_ceil(key_set.build_keys.size() + ((key_set.build_keys.size() + 7) / 8));
  const int slot_shift = 64 - std::countr_zero(slot_count);
  std::vector<std::uint16_t> filters(slot_count, 0);  // `filters[s]` = the combined tags of all build keys in slot `s`.
  for (const std::uint32_t key : key_set.build_keys) {
    const KeyHash hash = hash_key(key);
    std::uint16_t& filter = filters[hash.bits >> slot_shift];
    filter = static_cast<std::uint16_t>(filter | dse::kBloomTagTable.get_tag(hash).bits);
  }
  const auto passing_key_count = std::ranges::count_if(key_set.absent_keys, [&](std::uint32_t key) {
    const KeyHash hash = hash_key(key);
    const BloomTag tag = dse::kBloomTagTable.get_tag(hash);
    return (tag.bits & ~static_cast<unsigned>(filters[hash.bits >> slot_shift])) == 0;
  });
  return static_cast<double>(passing_key_count) / static_cast<double>(key_set.absent_keys.size());
}

//______________________________________________________________________________________
// Print the CSV row of one hash function on one key set.
template <typename HashKey>
void print_quality(std::ostream& output, const KeySet& key_set, std::size_t repetition_count,
                   std::string_view function_name, HashKey hash_key) {
  HashQuality quality = measure_cost(key_set.build_keys, repetition_count, hash_key);
  quality.false_positive_share = measure_false_positive_share(key_set, hash_key);
  output << key_set.name << ',' << function_name << ',' << quality.nanoseconds_per_hash << ','
         << quality.false_positive_share << ',' << quality.combined_bits << '\n';
}

//______________________________________________________________________________________
// Print one row per key set and hash function.
void print_measurements(std::ostream& output, const BenchmarkOptions& options) {
  // The first `tuple_count` keys fill the directory, the other ones are absent.
  const std::size_t key_count = options.tuple_count + options.probe_count;
  const auto dense_keys = std::views::iota(std::size_t{0}, key_count) |
                          std::views::transform([](std::size_t key) { return static_cast<std::uint32_t>(key); }) |
                          std::ranges::to<std::vector<std::uint32_t>>();

  // The finalizer of MurmurHash3 applied to the index: a bijection on 32-bit words, so different indexes give different
  // keys, and the keys look random. The seed shifts the range of the indexes.
  std::vector<std::uint32_t> random_keys(key_count);
  for (const std::size_t key_index : std::views::iota(std::size_t{0}, key_count)) {
    std::uint32_t mixed_index = static_cast<std::uint32_t>(key_index + options.seed);
    mixed_index = (mixed_index ^ (mixed_index >> 16U)) * 0x85EB'CA6BU;
    mixed_index = (mixed_index ^ (mixed_index >> 13U)) * 0xC2B2'AE35U;
    random_keys[key_index] = mixed_index ^ (mixed_index >> 16U);
  }

  const auto hash_narrow = [](std::uint32_t key) { return dse::compute_key_hash(NarrowJoinKey{key}); };
  const auto hash_widened = [](std::uint32_t key) { return dse::compute_key_hash(JoinKey{key}); };
  output << "keys,hash_function,ns_per_hash,false_positive_share,combined_bits\n";
  const auto split_keys = [&options](std::string_view name, std::span<const std::uint32_t> keys) {
    return KeySet{
        .name = name, .build_keys = keys.first(options.tuple_count), .absent_keys = keys.subspan(options.tuple_count)};
  };
  for (const KeySet& key_set : {split_keys("dense", dense_keys), split_keys("random", random_keys)}) {
    print_quality(output, key_set, options.repetition_count, "hash32", hash_narrow);
    print_quality(output, key_set, options.repetition_count, "hash64", hash_widened);
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 2 on invalid options.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  const auto parsed_options = BenchmarkOptions::parse(arguments);
  if (!parsed_options.has_value()) {
    std::cerr << BenchmarkOptions::kUsage << '\n';
    return 2;
  }
  print_measurements(std::cout, *parsed_options);
  return 0;
}
