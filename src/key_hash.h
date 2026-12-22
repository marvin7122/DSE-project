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
// Compute the hash of `key` from one `crc32` digest, so that keys spread evenly over both the high bits (directory
// slot) and the low bits (Bloom filter tag).
//
// Idea: the `crc32` instruction mixes all 64 input bits into a 32-bit digest in 3 cycles. The multiplier is
// `k * 2^32 + 1`, so the lower half of the product is the digest itself, whose highest 11 bits (hash bits 21 to 31)
// select the Bloom filter tag, and the upper half is the digest times `k`, whose highest bits select the directory
// slot.
//
// Optimization E037: the paper's `hash64` (Figure 8) computes a second digest with a different seed. A CRC is affine
// in its seed, so the two digests of an 8-byte key differ by the same constant for every key, and the second digest
// adds no information. One digest saves that instruction in every probe and every build pass.
// Source: Birler et al., Figure 8 (`hash32`), here with a 64-bit key as input of the digest.
// Evidence: research/experiments/037-single-crc-hash/ab.csv.
//
// Limitation: slot and tag depend on the same 32-bit digest, so two keys with equal digests get the same slot and the
// same tag, and the Bloom filter cannot tell these two keys apart. The two-digest hash has the same limitation.
//
// Defined in the header so that the compiler can inline it into the probe loop, which is the hot path of a join.
inline KeyHash compute_key_hash(JoinKey key) {
  constexpr std::uint64_t kMixingConstant = 0x8648'DBDBULL;  // The constant `k` of the paper for 32-bit keys.
  constexpr std::uint64_t kMultiplier = (kMixingConstant << 32U) + 1;
  // The paper does not state its seed; this is the lower seed of the former two-digest hash, the first 32
  // fractional bits of pi.
  constexpr std::uint32_t kSeed = 0x243F'6A88U;

  // `_mm_crc32_u64` returns the 32-bit digest zero-extended to 64 bits.
  const std::uint64_t digest = _mm_crc32_u64(kSeed, key.bits);
  return KeyHash{digest * kMultiplier};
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
