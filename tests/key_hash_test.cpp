#include "key_hash.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST
#include <nmmintrin.h>    // _mm_crc32_u32, _mm_crc32_u64

#include <algorithm>      // std::ranges::minmax
#include <cstddef>        // std::size_t
#include <cstdint>        // std::uint64_t
#include <random>         // std::mt19937_64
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
// Intent: document the known limitation of the paper's `hash64` (see `key_hash.h`): the two CRC digests of a key
// differ by the same constant for every key, so the upper digest adds no information. If this test ever fails, the
// hash function has changed and the comment in `key_hash.h` is out of date.
TEST(KeyHash, upperDigestIsDeterminedByLowerDigest) {
  constexpr std::uint32_t kLowerSeed = 0x243F'6A88U;  // The seeds of `compute_key_hash`.
  constexpr std::uint32_t kUpperSeed = 0x85A3'08D3U;
  std::mt19937_64 random_generator{1};  // Fixed seed, so that a failure can be reproduced.

  const std::uint64_t expected_difference = _mm_crc32_u64(kLowerSeed, 0) ^ _mm_crc32_u64(kUpperSeed, 0);
  for ([[maybe_unused]] const std::size_t round : std::views::iota(std::size_t{0}, std::size_t{10'000})) {
    const std::uint64_t key = random_generator();
    const std::uint64_t digest_difference = _mm_crc32_u64(kLowerSeed, key) ^ _mm_crc32_u64(kUpperSeed, key);
    ASSERT_EQ(digest_difference, expected_difference) << "key " << key;
  }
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
