#include "key_hash.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST
#include <nmmintrin.h>    // _mm_crc32_u32, _mm_crc32_u64

#include <algorithm>      // std::ranges::minmax
#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint32_t, std::uint64_t
#include <ranges>         // std::views::iota
#include <unordered_set>  // std::unordered_set
#include <vector>         // std::vector

namespace {

using dse::compute_key_hash;
using dse::JoinKey;
using dse::KeyHash;
using dse::NarrowJoinKey;
using ::testing::AllOf;
using ::testing::Ge;
using ::testing::Le;

//______________________________________________________________________________________
// Intent: the same key always receives the same hash, so that build and probe agree on the slot.
TEST(KeyHash, isDeterministic) { EXPECT_EQ(compute_key_hash(JoinKey{12'345}), compute_key_hash(JoinKey{12'345})); }

//______________________________________________________________________________________
// Intent: dense keys, the common case of row numbers and primary keys, receive pairwise distinct hashes.
TEST(KeyHash, denseKeysReceiveDistinctHashes) {
  constexpr std::uint64_t kKeyCount = std::uint64_t{1} << 20U;
  std::unordered_set<std::uint64_t> seen_hashes{};
  for (const std::size_t key : std::views::iota(std::size_t{0}, kKeyCount)) {
    seen_hashes.insert(compute_key_hash(JoinKey{key}).bits);
  }
  EXPECT_EQ(seen_hashes.size(), kKeyCount);
}

//______________________________________________________________________________________
// Intent: dense keys spread evenly over the highest bits, which select the directory slot: every one of 1024
// buckets receives within 10 % of the mean count.
TEST(KeyHash, denseKeysSpreadOverHighBits) {
  constexpr std::size_t kBucketCount = 1024;
  constexpr std::uint64_t kKeyCount = std::uint64_t{1} << 22U;
  std::vector<std::size_t> bucket_counts(kBucketCount, 0);  // `bucket_counts[b]` = keys whose 10 high bits are `b`.
  for (const std::size_t key : std::views::iota(std::size_t{0}, kKeyCount)) {
    ++bucket_counts[compute_key_hash(JoinKey{key}).bits >> 54U];
  }

  constexpr std::size_t kMeanCount = kKeyCount / kBucketCount;  // 4096.
  const auto [smallest_count, largest_count] = std::ranges::minmax(bucket_counts);
  EXPECT_THAT(smallest_count, Ge(kMeanCount * 9 / 10));
  EXPECT_THAT(largest_count, Le(kMeanCount * 11 / 10));
}

//______________________________________________________________________________________
// Intent: the hash of a 64-bit key is the single-digest formula `crc * ((k << 32) + 1)`: the lower half is the
// CRC digest itself, which carries the tag bits (21 to 31), and the upper half is the digest times `k`, which
// carries the slot bits. This is the true invariant of the construction; the two halves are not independent,
// because both are functions of the one digest.
TEST(KeyHash, matchesTheSingleDigestFormula) {
  constexpr std::uint32_t kSeed = 0x243F'6A88U;  // The seed of `compute_key_hash(JoinKey)`.
  constexpr std::uint32_t kMixingConstant = 0x8648'DBDBU;
  for (const std::uint64_t key : {0ULL, 1ULL, 12'345ULL, 0x1'0000'0000ULL, 0xFFFF'FFFF'FFFF'FFFFULL}) {
    const std::uint32_t digest = static_cast<std::uint32_t>(_mm_crc32_u64(kSeed, key));
    const KeyHash hash = compute_key_hash(JoinKey{key});
    EXPECT_EQ(static_cast<std::uint32_t>(hash.bits), digest) << "key " << key;
    EXPECT_EQ(static_cast<std::uint32_t>(hash.bits >> 32U), digest * kMixingConstant) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: pseudo-random keys spread evenly over the highest bits, which select the directory slot: every one of
// 1024 buckets receives within 10 % of the mean count. The keys are SplitMix64 outputs, so they look like hashed
// or otherwise random 64-bit keys rather than the dense row numbers of the tests above, whose CRC digests lie in
// a low-bit affine subspace.
TEST(KeyHash, splitMixKeysSpreadOverHighBits) {
  constexpr std::size_t kBucketCount = 1024;
  constexpr std::uint64_t kKeyCount = std::uint64_t{1} << 22U;
  std::vector<std::size_t> bucket_counts(kBucketCount, 0);  // `bucket_counts[b]` = keys whose 10 high bits are `b`.
  std::uint64_t generator_state = 1;                        // Fixed seed, so that a failure can be reproduced.
  for ([[maybe_unused]] const std::size_t round : std::views::iota(std::size_t{0}, kKeyCount)) {
    // One step of the SplitMix64 generator, as in `bloom_tag.h`.
    generator_state += 0x9E37'79B9'7F4A'7C15ULL;
    std::uint64_t key = generator_state;
    key = (key ^ (key >> 30U)) * 0xBF58'476D'1CE4'E5B9ULL;
    key = (key ^ (key >> 27U)) * 0x94D0'49BB'1331'11EBULL;
    key ^= key >> 31U;
    ++bucket_counts[compute_key_hash(JoinKey{key}).bits >> 54U];
  }

  constexpr std::size_t kMeanCount = kKeyCount / kBucketCount;  // 4096.
  const auto [smallest_count, largest_count] = std::ranges::minmax(bucket_counts);
  EXPECT_THAT(smallest_count, Ge(kMeanCount * 9 / 10));
  EXPECT_THAT(largest_count, Le(kMeanCount * 11 / 10));
}

//______________________________________________________________________________________
// Intent: the hash of a 32-bit key is the formula of Figure 8, `crc * ((k << 32) + 1)`: the lower half is the CRC
// digest, the upper half the digest times `k`.
TEST(NarrowKeyHash, matchesTheFormulaOfThePaper) {
  constexpr std::uint32_t kSeed = 0x243F'6A88U;  // The seed of `compute_key_hash(NarrowJoinKey)`.
  constexpr std::uint32_t kMixingConstant = 0x8648'DBDBU;
  for (const std::uint32_t key : {0U, 1U, 12'345U, 0xFFFF'FFFFU}) {
    const std::uint32_t digest = _mm_crc32_u32(kSeed, key);
    const KeyHash hash = compute_key_hash(NarrowJoinKey{key});
    EXPECT_EQ(static_cast<std::uint32_t>(hash.bits), digest) << "key " << key;
    EXPECT_EQ(static_cast<std::uint32_t>(hash.bits >> 32U), digest * kMixingConstant) << "key " << key;
  }
}

//______________________________________________________________________________________
// Intent: dense 32-bit keys receive pairwise distinct hashes and spread evenly over the highest bits: every one of
// 1024 buckets receives within 10 % of the mean count.
TEST(NarrowKeyHash, denseKeysReceiveDistinctAndEvenlySpreadHashes) {
  constexpr std::size_t kBucketCount = 1024;
  constexpr std::size_t kKeyCount = std::size_t{1} << 22U;
  std::vector<std::size_t> bucket_counts(kBucketCount, 0);  // `bucket_counts[b]` = keys whose 10 high bits are `b`.
  std::unordered_set<std::uint64_t> seen_hashes{};
  for (const std::size_t key : std::views::iota(std::size_t{0}, kKeyCount)) {
    const KeyHash hash = compute_key_hash(NarrowJoinKey{static_cast<std::uint32_t>(key)});
    seen_hashes.insert(hash.bits);
    ++bucket_counts[hash.bits >> 54U];
  }
  EXPECT_EQ(seen_hashes.size(), kKeyCount);

  constexpr std::size_t kMeanCount = kKeyCount / kBucketCount;  // 4096.
  const auto [smallest_count, largest_count] = std::ranges::minmax(bucket_counts);
  EXPECT_THAT(smallest_count, Ge(kMeanCount * 9 / 10));
  EXPECT_THAT(largest_count, Le(kMeanCount * 11 / 10));
}

}  // namespace
