#ifndef DSE_KEY_HASH_H
#define DSE_KEY_HASH_H

#include <nmmintrin.h>  // _mm_crc32_u32, _mm_crc32_u64 (SSE4.2)

#include <cstdint>  // std::uint32_t, std::uint64_t

#include "join_tuple.h"  // dse::JoinKey, dse::NarrowJoinKey

namespace dse {

// Represents the 64-bit hash of a join key. A type of its own, so that a hash cannot be mistaken for a key.
// The hash tables read two disjoint bit ranges of it: the highest bits select the directory slot, and bits 21 to 31
// select the Bloom filter tag (see `bloom_tag.h`).
struct KeyHash {
  std::uint64_t bits{};  // The hash value.

  // Compare two hashes by value.
  friend bool operator==(const KeyHash&, const KeyHash&) = default;
};

//______________________________________________________________________________________
// Compute the hash of `key` with the `hash64` function of Birler et al. (Figure 8), so that keys spread evenly over
// both the high bits (directory slot) and the low bits (Bloom filter tag).
//
// Idea: the `crc32` instruction mixes all 64 input bits into a 32-bit digest in about 3 cycles, which is far cheaper
// than a general-purpose hash such as xxh3. Two digests with different seeds fill the lower and upper half of a
// 64-bit word, and one multiplication by an odd constant spreads every input bit into the high bits of the product.
//
// Defined in the header so that the compiler can inline it into the probe loop, which is the hot path of a join.
//
// Known limitation, measured in `tests/key_hash_test.cpp`: a CRC is affine in its initial value, so
// `crc32(kSeed1, key) ^ crc32(kSeed2, key)` is the same constant for every key. The upper digest is therefore a
// function of the lower digest, and the hash carries 32 bits of entropy, not 64. Two keys with the same lower
// digest receive the same slot and the same tag, so the Bloom filter cannot tell them apart.
inline KeyHash compute_key_hash(JoinKey key) {
  // The mixing constant of the paper; odd, so that the multiplication is a bijection on 64-bit words.
  constexpr std::uint64_t kMixingConstant = 0x2545'F491'4F6C'DD1DULL;
  // The paper does not state its seeds; these are the first 64 fractional bits of pi, split into two halves.
  constexpr std::uint32_t kLowerSeed = 0x243F'6A88U;
  constexpr std::uint32_t kUpperSeed = 0x85A3'08D3U;

  // `_mm_crc32_u64` returns the 32-bit digest zero-extended to 64 bits.
  const std::uint64_t lower_digest = _mm_crc32_u64(kLowerSeed, key.bits);
  const std::uint64_t upper_digest = _mm_crc32_u64(kUpperSeed, key.bits);
  const std::uint64_t combined_digests = lower_digest | (upper_digest << 32U);
  return KeyHash{combined_digests * kMixingConstant};
}

//______________________________________________________________________________________
// Compute the hash of a 32-bit key with the `hash32` function of Birler et al. (Figure 8), which needs one `crc32`
// instruction instead of two.
//
// Idea: the multiplier is `k * 2^32 + 1`, so the lower half of the product is the digest itself, which selects the
// Bloom filter tag, and the upper half is the digest times `k`, which selects the slot. For a fixed seed, `crc32` is a
// bijection on 32-bit keys, so different keys always receive different hashes.
inline KeyHash compute_key_hash(NarrowJoinKey key) {
  constexpr std::uint64_t kMixingConstant = 0x8648'DBDBULL;  // The constant `k` of the paper for 32-bit keys.
  constexpr std::uint64_t kMultiplier = (kMixingConstant << 32U) + 1;
  // The paper does not state its seed; this is the lower seed of the 64-bit hash.
  constexpr std::uint32_t kSeed = 0x243F'6A88U;

  const std::uint64_t digest = _mm_crc32_u32(kSeed, key.bits);
  return KeyHash{digest * kMultiplier};
}

}  // namespace dse

#endif  // DSE_KEY_HASH_H
