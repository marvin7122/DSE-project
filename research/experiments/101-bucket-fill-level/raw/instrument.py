import sys

d = sys.argv[1]


def sub(f, old, new):
    s = open(f).read()
    assert old in s, (f, old)
    open(f, "w").write(s.replace(old, new, 1))


h = d + "/src/bucket_table.h"
sub(h, "#include <array>      // std::array", "#include <array>\n#include <atomic>\n#include <cstdio>\n#include <memory>")
sub(h, "namespace dse {\n", """namespace dse {

// E101 measurement only: prints the probe counts of one table when it is destroyed.
struct ProbeCounts {
  std::atomic<std::uint64_t> probes{0}, buckets_read{0};
  ~ProbeCounts() {
    if (probes.load() != 0) {
      std::fprintf(stderr, "E101 probe probes=%llu buckets_per_probe=%.4f\\n",
                   static_cast<unsigned long long>(probes.load()),
                   static_cast<double>(buckets_read.load()) / static_cast<double>(probes.load()));
    }
  }
};
""")
sub(h, "  JoinKey absent_key_;          // The key of a free place.",
    "  std::shared_ptr<ProbeCounts> probe_counts_ = std::make_shared<ProbeCounts>();\n  JoinKey absent_key_;")
sub(h, "    std::size_t match_count = 0;\n", "    std::size_t match_count = 0;\n    std::uint64_t buckets_read = probe_count;\n")
sub(h, "          bucket_index = get_next_bucket(bucket_index);\n          place_bits",
    "          ++buckets_read;\n          bucket_index = get_next_bucket(bucket_index);\n          place_bits")
sub(h, "    return match_count;\n  }\n};",
    "    probe_counts_->probes.fetch_add(probe_count, std::memory_order_relaxed);\n"
    "    probe_counts_->buckets_read.fetch_add(buckets_read, std::memory_order_relaxed);\n"
    "    return match_count;\n  }\n};")
c = d + "/src/bucket_table.cpp"
sub(c, "#include <bit>        // std::bit_ceil, std::has_single_bit", "#include <bit>\n#include <chrono>\n#include <cstdio>\n#include <vector>")
sub(c, "namespace dse {\n", """namespace dse {

namespace {
std::atomic<bool> e101_duplicate{false}, e101_long_chain{false};
}  // namespace
""")
sub(c, "  BasicBucketTable table{absent_key, bucket_count",
    "  e101_duplicate = false;\n  e101_long_chain = false;\n  const auto e101_start = std::chrono::steady_clock::now();\n"
    "  BasicBucketTable table{absent_key, bucket_count")
sub(c, "  if (has_failed.load(std::memory_order_relaxed)) {\n    return std::nullopt;", """  const double e101_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - e101_start).count();
  {
    // Simulates the insertion without a chain limit.
    const std::size_t per_partition = bucket_count / partition_count;
    double hit_sum = 0, miss_sum = 0;
    std::size_t hit_max = 0, miss_max = 0, over_limit = 0;
    for (std::size_t p = 0; p < partition_count; ++p) {
      std::vector<std::uint8_t> used(per_partition, 0);
      std::size_t placed = 0;
      build_side.for_each_tuple(p, [&](const Tuple& tuple) {
        if (placed >= per_partition * kPlacesPerBucket) return;
        std::size_t b = (compute_key_hash(tuple.key).bits >> table.bucket_shift_) & (per_partition - 1);
        std::size_t length = 1;
        while (used[b] == kPlacesPerBucket) { b = (b + 1) & (per_partition - 1); ++length; }
        ++used[b];
        ++placed;
        hit_sum += static_cast<double>(length);
        hit_max = std::max(hit_max, length);
        over_limit += static_cast<std::size_t>(length > 32);
      });
      std::size_t run = 0;
      for (std::size_t i = 2 * per_partition; i-- > 0;) {
        run = used[i % per_partition] == kPlacesPerBucket ? std::min(run + 1, per_partition) : 0;
        if (i < per_partition) {
          miss_sum += static_cast<double>(run + 1);
          miss_max = std::max(miss_max, run + 1);
        }
      }
    }
    std::fprintf(stderr,
                 "E101 build width=%zu tuples=%zu partitions=%zu buckets=%zu fill=%.3f result=%s ms=%.2f "
                 "hit_mean=%.3f hit_max=%zu over32=%zu miss_mean=%.3f miss_max=%zu\\n",
                 sizeof(Tuple), tuple_count, partition_count, bucket_count,
                 static_cast<double>(tuple_count) / static_cast<double>(bucket_count * kPlacesPerBucket),
                 !has_failed.load() ? "ok" : (e101_long_chain.load() ? "long_chain" : "duplicate"), e101_ms,
                 hit_sum / static_cast<double>(std::max<std::size_t>(tuple_count, 1)), hit_max, over_limit,
                 miss_sum / static_cast<double>(bucket_count), miss_max);
  }
  if (has_failed.load(std::memory_order_relaxed)) {
    return std::nullopt;""")
sub(c, "        is_complete = duplicate_keys == DuplicateKeys::kKeepOne;\n",
    "        is_complete = duplicate_keys == DuplicateKeys::kKeepOne;\n        if (!is_complete) e101_duplicate = true;\n")
sub(c, "    is_complete = false;  // The chain is too long.", "    is_complete = false;\n    e101_long_chain = true;")
j = d + "/duckdb_extension/src/join_table.cpp"
sub(j, "#include <cassert>    // assert", "#include <cassert>\n#include <cstdio>")
sub(j, "  if (key_range.has_value() && Basic",
    "  std::fprintf(stderr, \"E101 table width=%zu tuples=%zu dense=%d key_range=%d\\n\", sizeof(Tuple), tuple_count,\n"
    "               key_range.has_value() && BasicDenseKeyTable<Tuple>::is_suited_for(*key_range, tuple_count),\n"
    "               key_range.has_value());\n  if (key_range.has_value() && Basic")
