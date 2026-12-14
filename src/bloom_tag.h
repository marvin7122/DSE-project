#ifndef DSE_BLOOM_TAG_H
#define DSE_BLOOM_TAG_H

#include <array>    // std::array
#include <bit>      // std::popcount
#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint16_t, std::uint32_t, std::uint64_t
#include <ranges>   // std::views::iota

#include "key_hash.h"  // dse::KeyHash

namespace dse {

inline constexpr int kBloomTagBitCount = 4;                  // The number of set bits in every tag.
inline constexpr std::size_t kBloomTagTableSize = 2048;      // The number of tag table entries; a power of two.
inline constexpr std::size_t kDistinctBloomTagCount = 1820;  // `16 choose 4`: the number of distinct 4-bit tags.

// Represents the Bloom filter tag of one key: a 16-bit word with exactly 4 set bits.
//
// A directory slot of the unchained hash table stores the bitwise OR of the tags of all its tuples (a 16-bit
// register-blocked Bloom filter, Birler et al. Section 3.2). A probe key can only match a tuple of the slot if every
// bit of its tag is set in that filter.
struct BloomTag {
  std::uint16_t bits{};  // The 16 filter bits; 4 of them are set in every tag that `BloomTagTable` returns.

  // Compare two tags by value.
  friend bool operator==(const BloomTag&, const BloomTag&) = default;
};

// Represents the precomputed lookup table that maps a key hash to its Bloom filter tag (Birler et al. Figure 6).
//
// Idea: computing 4 bit positions from a hash at probe time costs over a dozen instructions. Instead, the table holds
// every one of the `16 choose 4 = 1820` words with exactly 4 set bits, padded to `2^11 = 2048` entries, so that 11
// hash bits index it with one shift and one load. The table occupies 4 KiB, which is one page and one TLB entry.
class BloomTagTable {
 private:
  static constexpr int kIndexBitCount =
      11;  // `log2(kBloomTagTableSize)`: the number of hash bits that index the table.

  // `tags_[i]` = the tag of every hash whose bits 21 to 31 equal `i`. Entries `0` to `1819` hold the 1820 distinct
  // tags in increasing order; entries `1820` to `2047` repeat pseudo-randomly chosen ones of those tags.
  std::array<std::uint16_t, kBloomTagTableSize> tags_{};

  //______________________________________________________________________________________
  // Return the next value of the SplitMix64 generator and advance `state`, so that the table padding is
  // pseudo-random but identical in every build.
  static constexpr std::uint64_t next_split_mix_value(std::uint64_t& state) {
    state += 0x9E37'79B9'7F4A'7C15ULL;
    std::uint64_t mixed_value = state;
    mixed_value = (mixed_value ^ (mixed_value >> 30U)) * 0xBF58'476D'1CE4'E5B9ULL;
    mixed_value = (mixed_value ^ (mixed_value >> 27U)) * 0x94D0'49BB'1331'11EBULL;
    return mixed_value ^ (mixed_value >> 31U);
  }

  //______________________________________________________________________________________
  // Return the filled table: all distinct 4-bit tags, then uniformly sampled repetitions of them as padding.
  static constexpr std::array<std::uint16_t, kBloomTagTableSize> generate_tags() {
    std::array<std::uint16_t, kBloomTagTableSize> generated_tags{};

    // Step 1: walk all 16-bit words in increasing order and keep those with exactly 4 set bits.
    std::size_t distinct_tag_count = 0;
    for (const std::size_t word : std::views::iota(std::size_t{0}, std::size_t{1} << 16U)) {
      if (std::popcount(word) == kBloomTagBitCount) {
        generated_tags.at(distinct_tag_count) = static_cast<std::uint16_t>(word);
        ++distinct_tag_count;
      }
    }

    // Step 2: fill the remaining 228 entries with tags sampled uniformly from the 1820 distinct tags. The paper pads
    // this way, so that an index needs no range reduction; the padding raises the false-positive rate only from
    // 1/169 to 1/168, because a few tags now occur twice.
    std::uint64_t generator_state = 1;
    for (const std::size_t padding_index : std::views::iota(kDistinctBloomTagCount, kBloomTagTableSize)) {
      const std::size_t sampled_index = next_split_mix_value(generator_state) % kDistinctBloomTagCount;
      generated_tags.at(padding_index) = generated_tags.at(sampled_index);
    }
    return generated_tags;
  }

  //______________________________________________________________________________________
  // Return the tag that the table stores at `tag_index`, without a range check in release builds, because every probe
  // performs this load.
  // Requires: `tag_index < kBloomTagTableSize`.
  [[nodiscard]] constexpr BloomTag load_tag(std::size_t tag_index) const {
    assert(tag_index < kBloomTagTableSize && "load_tag() got an index behind the last entry of the tag table.");
    return BloomTag{tags_[tag_index]};
  }

 public:
  //______________________________________________________________________________________
  // Construct the table at compile time, so that a probe pays nothing to initialise the table.
  consteval BloomTagTable() : tags_{generate_tags()} {}

  //______________________________________________________________________________________
  // Return the tag of `hash`, chosen by hash bits 21 to 31.
  //
  // Those bits are disjoint from the slot bits as long as the directory has at most `2^32` slots, because the slot
  // index takes the highest bits (see `UnchainedHashTable`).
  [[nodiscard]] constexpr BloomTag get_tag(KeyHash hash) const {
    // Keep the lower 32 bits, then their 11 highest bits; this compiles to one shift (Figure 6, line 3).
    const std::uint32_t lower_hash_bits = static_cast<std::uint32_t>(hash.bits);
    const std::uint32_t tag_index = lower_hash_bits >> (32U - kIndexBitCount);
    return load_tag(tag_index);
  }

  //______________________________________________________________________________________
  // Return the table entry at `tag_index`, so that tests can inspect the table.
  // Requires: `tag_index < kBloomTagTableSize`.
  [[nodiscard]] constexpr BloomTag get_tag_at(std::size_t tag_index) const { return load_tag(tag_index); }
};

// The one tag table that all hash tables share; built by the compiler and placed in read-only memory.
inline constexpr BloomTagTable kBloomTagTable{};

}  // namespace dse

#endif  // DSE_BLOOM_TAG_H
