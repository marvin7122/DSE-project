import sys

# Adds the E107 counters to a copy of the source: instrument.py <copy>. Measurement only, never part of the source.
directory = sys.argv[1]


def substitute(path, old, new):
    text = open(path).read()
    assert text.count(old) >= 1, (path, old)
    open(path, "w").write(text.replace(old, new, 1))


header = directory + "/src/bucket_table.h"
substitute(header, "#include <array>      // std::array",
           "#include <array>\n#include <atomic>\n#include <cstdio>\n#include <memory>")
substitute(header, "namespace dse {\n", """namespace dse {

// E107 measurement only: prints the probe counts of one table when it is destroyed.
struct ProbeCounts {
  std::size_t width{0}, tuples{0}, buckets{0}, places{0};
  std::atomic<std::uint64_t> probes{0}, hits{0}, hit_buckets{0}, miss_buckets{0};
  ~ProbeCounts() {
    if (buckets != 0) {
      std::fprintf(stderr, "E107 bucket width=%zu tuples=%zu buckets=%zu fill=%.3f probes=%llu hits=%llu "
                   "hit_buckets=%llu miss_buckets=%llu\\n",
                   width, tuples, buckets, static_cast<double>(tuples) / static_cast<double>(places),
                   static_cast<unsigned long long>(probes.load()), static_cast<unsigned long long>(hits.load()),
                   static_cast<unsigned long long>(hit_buckets.load()),
                   static_cast<unsigned long long>(miss_buckets.load()));
    }
  }
};
""")
substitute(header, "  JoinKey absent_key_;          // The key of a free place.",
           "  std::shared_ptr<ProbeCounts> probe_counts_ = std::make_shared<ProbeCounts>();\n  JoinKey absent_key_;")
substitute(header, "    std::size_t match_count = 0;\n",
           "    std::size_t match_count = 0;\n    std::uint64_t hits = 0, hit_buckets = 0, miss_buckets = 0;\n")
substitute(header, "        std::size_t bucket_index = first_buckets[step_index];\n",
           "        std::size_t bucket_index = first_buckets[step_index];\n        std::uint64_t read = 1;\n")
substitute(header, "          bucket_index = get_next_bucket(bucket_index);\n          place_bits",
           "          ++read;\n          bucket_index = get_next_bucket(bucket_index);\n          place_bits")
counted = "        match_count += static_cast<std::size_t>(place_bits != 0) & static_cast<std::size_t>(key != absent_key_);\n"
substitute(header, counted, counted +
           "        if (place_bits != 0 && key != absent_key_) {\n          ++hits;\n          hit_buckets += read;\n"
           "        } else {\n          miss_buckets += read;\n        }\n")
substitute(header, "    return match_count;\n  }\n};",
           "    probe_counts_->probes.fetch_add(probe_count, std::memory_order_relaxed);\n"
           "    probe_counts_->hits.fetch_add(hits, std::memory_order_relaxed);\n"
           "    probe_counts_->hit_buckets.fetch_add(hit_buckets, std::memory_order_relaxed);\n"
           "    probe_counts_->miss_buckets.fetch_add(miss_buckets, std::memory_order_relaxed);\n"
           "    return match_count;\n  }\n};")
source = directory + "/src/bucket_table.cpp"
substitute(source, "  return std::optional<BasicBucketTable>{std::move(table)};",
           "  table.probe_counts_->width = sizeof(Tuple);\n  table.probe_counts_->tuples = tuple_count;\n"
           "  table.probe_counts_->buckets = bucket_count;\n"
           "  table.probe_counts_->places = bucket_count * kPlacesPerBucket;\n"
           "  return std::optional<BasicBucketTable>{std::move(table)};")
join = directory + "/duckdb_extension/src/join_table.cpp"
substitute(join, "#include <cassert>    // assert", "#include <cassert>\n#include <cstdio>")
unchained = "    table.template emplace<BasicUnchainedHashTable<Tuple>>(build_side, team);"
substitute(join, unchained,
           "    std::fprintf(stderr, \"E107 unchained width=%zu tuples=%zu\\n\", sizeof(Tuple), tuple_count);\n" + unchained)
