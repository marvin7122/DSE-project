// Google Benchmark cases of `dse_micro_bench` for the classes that the DuckDB extension (`duckdb_extension/`) uses, all
// with one thread. `BENCHMARK_MAIN` is in `micro_bench.cpp`.
//
// The cases call the functions that the extension calls, with its block sizes and its chunk size of 2'048 rows:
//   collect_<width>                     `Sink`: append to `TupleBlocks`, extend the `KeyRange`, write keys and values
//   build_bucket_<width>                `build_table`: partition the build side, then `BasicBucketTable::try_build`
//   build_dense_<width>                 `build_table` for keys from a small range: `BasicDenseKeyTable`
//   build_unchained_<width>             `build_table` for the rest, here duplicate keys: `BasicUnchainedHashTable`
//   probe_bucket_<width>                `find_unique_matches`
//   probe_dense_<width>                 `find_unique_matches`
//   probe_dense_duplicates_<width>      `for_each_match_batched`
//   probe_unchained_duplicates_<width>  `for_each_tuple_match_batched`
//   pack_values, unpack_values          `PackedColumn`, with three values in the word of a narrow tuple
// `<width>` is `narrow` (16-byte tuple, one value) or `wide` (32-byte tuple, three values). `in_l2` cases have 4'096
// build tuples, `beyond_l2` cases 720'720 (the bucket table of wide tuples: 524'288). `hit_all`: every probe key has a
// match, `hit_tenth`: one in ten. In the duplicate cases, every probe key has eight matches.
//
// Not covered, because it needs DuckDB: reading the columns of a `DataChunk`, the handling of NULL, storing and
// gathering whole rows, keys of several columns, the filters of the scans, and `build_table` itself, whose choice of
// the partition count for one worker is repeated here.
//
// Every case checks its result once, outside of the timed loop, and reports an error instead of a time if it is wrong.

#include <benchmark/benchmark.h>

#include <algorithm>  // std::min, std::ranges::equal, std::ranges::shuffle, std::ranges::transform
#include <array>      // std::array
#include <cassert>    // assert
#include <concepts>   // std::same_as
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint32_t, std::uint64_t, std::uint8_t
#include <optional>   // std::optional
#include <random>     // std::mt19937_64, std::uniform_int_distribution
#include <ranges>     // std::views::iota, std::views::stride, std::views::zip
#include <span>       // std::span
#include <vector>     // std::vector

#include "adaptive_filter_choice.h"  // dse::AdaptiveFilterChoice
#include "bucket_table.h"            // dse::BasicBucketTable, dse::DuplicateKeys
#include "dense_key_table.h"         // dse::BasicDenseKeyTable, dse::KeyRange
#include "join_tuple.h"              // dse::JoinKey, dse::Payload, dse::ProbeTuple, dse::SizedBuildTuple
#include "micro_helpers.h"           // dse::micro::report_items
#include "packed_values.h"           // dse::PackedLayout, dse::ValueRange
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "tuple_blocks.h"            // dse::TupleBlocks
#include "unchained_hash_table.h"    // dse::BasicUnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam
#include "workload.h"                // dse::get_distinct_key

namespace {

using dse::AdaptiveFilterChoice;
using dse::BasicBucketTable;
using dse::BasicDenseKeyTable;
using dse::BasicPartitionedBuildSide;
using dse::BasicUnchainedHashTable;
using dse::JoinKey;
using dse::KeyRange;
using dse::Payload;
using dse::ProbeTuple;
using dse::TupleBlocks;
using dse::WorkerTeam;
using dse::micro::report_items;

using NarrowTuple = dse::SizedBuildTuple<16>;  // As `dse::NarrowTuple` of the extension, whose header needs DuckDB.
using WideTuple = dse::SizedBuildTuple<32>;    // As `dse::WideTuple` of the extension.

constexpr std::size_t kChunkRows = 2'048;               // `STANDARD_VECTOR_SIZE` of DuckDB.
constexpr std::size_t kSmallBuildCount = 4'096;         // Tables of at most 256 KiB, which fit into the L2 cache.
constexpr std::size_t kLargeBuildCount = 720'720;       // The table size of the paper, as in `micro_bench.cpp`.
constexpr std::size_t kLargeWideBucketCount = 524'288;  // For the bucket table of wide tuples, see below.
constexpr std::size_t kProbeKeyCount = 262'144;         // Probes per iteration, 128 chunks.
constexpr std::size_t kDuplicateMultiplicity = 8;       // Tuples per key of the duplicate cases.
constexpr std::size_t kPackedColumnCount = 3;           // The most values that one word holds.
constexpr std::uint64_t kSeed = 2024;                   // Seed of every generated list.

// Represents the number of build tuples of a case.
enum class BuildSize : std::uint8_t { kInL2, kBeyondL2 };

// Represents how the keys are spread: at random over all numbers, or every second number from 0 on, so that the dense
// key table is suited and has to read its bitmap.
enum class KeySpread : std::uint8_t { kAllNumbers, kSmallRange };

// Represents which share of the probe keys has a match.
enum class ProbeHits : std::uint8_t { kAll, kTenth };

//______________________________________________________________________________________________________________________
// Return the number of build tuples of `build_size`.
constexpr std::size_t get_build_count(BuildSize build_size) {
  // Nothing to assert: both values of the type are handled.
  return build_size == BuildSize::kInL2 ? kSmallBuildCount : kLargeBuildCount;
}

//______________________________________________________________________________________________________________________
// Return the number of build tuples of a bucket table case of `build_size`. A bucket holds only two wide tuples, and
// with `kLargeBuildCount` keys one chain gets longer than the table allows, so that `try_build` returns nothing. The
// extension then uses the unchained table, so the large wide cases take fewer tuples.
template <typename Tuple>
constexpr std::size_t get_bucket_build_count(BuildSize build_size) {
  // Nothing to assert: both values of the type are handled.
  const bool is_large_and_wide = build_size == BuildSize::kBeyondL2 && sizeof(Tuple) == sizeof(WideTuple);
  return is_large_and_wide ? kLargeWideBucketCount : get_build_count(build_size);
}

//______________________________________________________________________________________________________________________
// Return the number of matches of `kProbeKeyCount` probes of a table with unique keys.
constexpr std::size_t get_hit_count(ProbeHits probe_hits) {
  // Nothing to assert: both values of the type are handled.
  return probe_hits == ProbeHits::kAll ? kProbeKeyCount : kProbeKeyCount / 10;
}

//______________________________________________________________________________________________________________________
// Return the key with number `key_number`; different numbers give different keys.
JoinKey make_key(std::uint64_t key_number, KeySpread key_spread) {
  // Nothing to assert: every number is legal.
  return key_spread == KeySpread::kAllNumbers ? dse::get_distinct_key(key_number) : JoinKey{2 * key_number};
}

// Represents the columns of a build side, as the chunks of `Sink` deliver them.
struct BuildColumns {
  std::vector<JoinKey> keys{};                                                 // The key of every row.
  std::array<std::vector<std::uint64_t>, kPackedColumnCount> value_columns{};  // A narrow tuple takes the first one.
};

//______________________________________________________________________________________________________________________
// Return `row_count` rows in random order, with every key `multiplicity` times.
BuildColumns make_build_columns(std::size_t row_count, std::size_t multiplicity, KeySpread key_spread) {
  assert(multiplicity > 0 && row_count % multiplicity == 0 && "Every key needs the same number of rows.");
  BuildColumns columns{};
  for (const std::size_t row_index : std::views::iota(std::size_t{0}, row_count)) {
    columns.keys.push_back(make_key(row_index / multiplicity, key_spread));
  }
  std::mt19937_64 random_engine{kSeed};
  std::ranges::shuffle(columns.keys, random_engine);
  std::size_t column_index = 0;
  for (std::vector<std::uint64_t>& value_column : columns.value_columns) {
    for (const std::size_t row_index : std::views::iota(std::size_t{0}, row_count)) {
      value_column.push_back(row_index + column_index);
    }
    ++column_index;
  }
  return columns;
}

//______________________________________________________________________________________________________________________
// Return the keys of `columns` as the raw column that a probe reads.
std::vector<std::uint64_t> get_key_column(const BuildColumns& columns) {
  // Nothing to assert: every list of keys is legal.
  std::vector<std::uint64_t> key_column(columns.keys.size());
  std::ranges::transform(columns.keys, key_column.begin(), &JoinKey::bits);
  return key_column;
}

//______________________________________________________________________________________________________________________
// Return the key column of a probe side of `kProbeKeyCount` rows in random order for `distinct_key_count` build keys.
// Exactly all rows or one tenth of them, as `probe_hits` says, have a key of the build side.
std::vector<std::uint64_t> make_probe_column(std::size_t distinct_key_count, ProbeHits probe_hits,
                                             KeySpread key_spread) {
  assert(distinct_key_count > 0 && "A probe key with a match needs a build key.");
  std::mt19937_64 random_engine{kSeed + 1};
  std::uniform_int_distribution<std::uint64_t> pick_key_number{0, distinct_key_count - 1};
  std::vector<std::uint64_t> probe_column{};
  for (const std::size_t row_index : std::views::iota(std::size_t{0}, kProbeKeyCount)) {
    const std::uint64_t key_number = pick_key_number(random_engine);
    if (row_index < get_hit_count(probe_hits)) {
      probe_column.push_back(make_key(key_number, key_spread).bits);
    } else if (key_spread == KeySpread::kAllNumbers) {
      probe_column.push_back(make_key(distinct_key_count + key_number, key_spread).bits);
    } else {
      // An odd number between two build keys, so that the probe reads the bitmap and finds no bit.
      probe_column.push_back(make_key(key_number, key_spread).bits + 1);
    }
  }
  std::ranges::shuffle(probe_column, random_engine);
  return probe_column;
}

// Represents the collected build side of one thread.
template <typename Tuple>
struct CollectedBuildSide {
  TupleBlocks<Tuple> tuple_blocks{};    // One tuple per row.
  std::optional<KeyRange> key_range{};  // The range of the keys; empty if there is no row.
};

//______________________________________________________________________________________________________________________
// Collect the rows of `columns` chunk by chunk, as `Sink` of the extension does.
template <typename Tuple>
CollectedBuildSide<Tuple> collect_tuples(const BuildColumns& columns) {
  constexpr std::size_t kValueCount = BasicDenseKeyTable<Tuple>::kValueCount;
  CollectedBuildSide<Tuple> build_side{};
  const std::span<const JoinKey> keys{columns.keys};
  for (const std::size_t first_row : std::views::iota(std::size_t{0}, keys.size()) | std::views::stride(kChunkRows)) {
    const std::span<const JoinKey> chunk_keys = keys.subspan(first_row, std::min(kChunkRows, keys.size() - first_row));
    const KeyRange chunk_range{chunk_keys};
    if (build_side.key_range.has_value()) {
      build_side.key_range->extend_by(chunk_range);
    } else {
      build_side.key_range = chunk_range;
    }
    const std::span<Tuple> new_tuples = build_side.tuple_blocks.append(chunk_keys.size()).tuples;
    std::ranges::transform(chunk_keys, new_tuples.begin(), [](JoinKey key) { return Tuple{.key = key}; });
    for (const std::size_t value_index : std::views::iota(std::size_t{0}, kValueCount)) {
      const std::span<const std::uint64_t> chunk_values =
          std::span{columns.value_columns[value_index]}.subspan(first_row, new_tuples.size());
      for (auto&& [tuple, value] : std::views::zip(new_tuples, chunk_values)) {
        dse::get_value(tuple, value_index) = value;
      }
    }
  }
  return build_side;
}

//______________________________________________________________________________________________________________________
// Return the partitioned build side of `tuple_count` tuples in `tuple_ranges`, with the partition count that
// `build_table` of the extension chooses for one worker (`duckdb_extension/src/join_table.cpp`).
template <typename Tuple>
BasicPartitionedBuildSide<Tuple> partition_tuples(std::span<const std::span<const Tuple>> tuple_ranges,
                                                  std::size_t tuple_count, WorkerTeam& team) {
  assert(team.get_worker_count() == 1 && "The partition count here is the one for a single worker.");
  constexpr std::size_t kLargestPartitionBytes = std::size_t{1} << 17U;
  const auto partition_count = dse::PartitionCount::round_up((tuple_count * sizeof(Tuple)) / kLargestPartitionBytes);
  return BasicPartitionedBuildSide<Tuple>{tuple_ranges, partition_count, team};
}

//______________________________________________________________________________________________________________________
// Return the bucket table of the tuples in `tuple_ranges`, or nothing if the keys are not unique.
template <typename Tuple>
std::optional<BasicBucketTable<Tuple>> build_bucket_table(std::span<const std::span<const Tuple>> tuple_ranges,
                                                          std::size_t tuple_count, const KeyRange& key_range,
                                                          WorkerTeam& team) {
  assert(key_range.find_absent_key().has_value() && "The bucket table needs a key that no tuple has.");
  const BasicPartitionedBuildSide<Tuple> build_side = partition_tuples(tuple_ranges, tuple_count, team);
  return BasicBucketTable<Tuple>::try_build(build_side, key_range.find_absent_key().value(),
                                            dse::DuplicateKeys::kRefuse, team);
}

// Represents the lists that receive the matches of one chunk.
template <typename Tuple>
struct MatchLists {
  static constexpr std::size_t kValueCount = BasicDenseKeyTable<Tuple>::kValueCount;
  static constexpr std::size_t kLength = kChunkRows * kDuplicateMultiplicity;  // The most matches of one chunk.

  std::vector<std::uint32_t> rows = std::vector<std::uint32_t>(kLength);  // The probe rows of the matches.
  std::array<std::vector<std::uint64_t>, kValueCount> values{};           // The values of the matches.
  std::vector<ProbeTuple> probe_tuples{};  // The keys of the chunk, for tables with duplicate keys.

  //______________________________________________________________________________________
  // Construct empty lists of full length.
  MatchLists() {
    for (std::vector<std::uint64_t>& value_list : values) {
      value_list.resize(kLength);
    }
  }
};

//______________________________________________________________________________________________________________________
// Probe `table`, which finds at most one match per row, with `probe_column` chunk by chunk, and return the number of
// matches.
template <typename Tuple, typename Table>
std::size_t probe_unique_keys(const Table& table, std::span<const std::uint64_t> probe_column,
                              MatchLists<Tuple>& matches) {
  // Nothing to assert: the lists are longer than a chunk by construction.
  std::array<std::span<std::uint64_t>, MatchLists<Tuple>::kValueCount> value_spans{};
  for (auto&& [value_span, value_list] : std::views::zip(value_spans, matches.values)) {
    value_span = value_list;
  }
  // Every pass over the probe side starts without a chosen filter, as a thread of the extension does.
  [[maybe_unused]] AdaptiveFilterChoice filter_choice{};
  std::size_t match_count = 0;
  for (const std::size_t first_row :
       std::views::iota(std::size_t{0}, probe_column.size()) | std::views::stride(kChunkRows)) {
    const std::span<const std::uint64_t> chunk =
        probe_column.subspan(first_row, std::min(kChunkRows, probe_column.size() - first_row));
    const auto get_key = [chunk](std::size_t row_index) { return JoinKey{chunk[row_index]}; };
    if constexpr (std::same_as<Table, BasicBucketTable<Tuple>>) {
      match_count += table.find_unique_matches(chunk.size(), get_key, matches.rows, value_spans, filter_choice);
    } else {
      match_count += table.find_unique_matches(chunk.size(), get_key, matches.rows, value_spans);
    }
    benchmark::ClobberMemory();  // Every chunk overwrites the lists, and every write must happen.
  }
  return match_count;
}

//______________________________________________________________________________________________________________________
// Call `on_match(probe_tuple, build_values)` for every match of `probe_tuples` in the dense key table.
template <typename Tuple, typename OnMatch>
void visit_matches(const BasicDenseKeyTable<Tuple>& table, std::span<const ProbeTuple> probe_tuples, OnMatch on_match) {
  // Nothing to assert: every list of probe tuples is legal.
  table.for_each_match_batched(probe_tuples, on_match);
}

//______________________________________________________________________________________________________________________
// Call `on_match(probe_tuple, build_values)` for every match of `probe_tuples` in the unchained table.
template <typename Tuple, typename OnMatch>
void visit_matches(const BasicUnchainedHashTable<Tuple>& table, std::span<const ProbeTuple> probe_tuples,
                   OnMatch on_match) {
  // Nothing to assert: every list of probe tuples is legal.
  table.for_each_tuple_match_batched(probe_tuples,
                                     [&on_match](const ProbeTuple& probe_tuple, const Tuple& build_tuple) {
                                       on_match(probe_tuple, dse::collect_values(build_tuple));
                                     });
}

//______________________________________________________________________________________________________________________
// Probe `table`, which can find several matches per row, with `probe_column` chunk by chunk, as `probe_chunk` of the
// extension does, and return the number of matches.
template <typename Tuple, typename Table>
std::size_t probe_duplicate_keys(const Table& table, std::span<const std::uint64_t> probe_column,
                                 MatchLists<Tuple>& matches) {
  // Nothing to assert here: the length of the lists is checked for every match.
  using Values = BasicDenseKeyTable<Tuple>::Values;
  std::size_t total_match_count = 0;
  for (const std::size_t first_row :
       std::views::iota(std::size_t{0}, probe_column.size()) | std::views::stride(kChunkRows)) {
    const std::span<const std::uint64_t> chunk =
        probe_column.subspan(first_row, std::min(kChunkRows, probe_column.size() - first_row));
    matches.probe_tuples.clear();
    for (const std::size_t row_index : std::views::iota(std::size_t{0}, chunk.size())) {
      matches.probe_tuples.push_back(ProbeTuple{.key = JoinKey{chunk[row_index]}, .payload = Payload{row_index}});
    }
    std::size_t match_count = 0;
    visit_matches(table, std::span<const ProbeTuple>{matches.probe_tuples},
                  [&matches, &match_count](const ProbeTuple& probe_tuple, const Values& build_values) {
                    assert(match_count < matches.rows.size() && "A chunk has more matches than the lists hold.");
                    matches.rows[match_count] = static_cast<std::uint32_t>(probe_tuple.payload.bits);
                    for (auto&& [value_list, value] : std::views::zip(matches.values, build_values)) {
                      value_list[match_count] = value;
                    }
                    ++match_count;
                  });
    total_match_count += match_count;
    benchmark::ClobberMemory();  // Every chunk overwrites the lists, and every write must happen.
  }
  return total_match_count;
}

//______________________________________________________________________________________________________________________
// Check that `probe_once()` finds `expected_match_count` matches, then measure it.
template <typename ProbeOnce>
void measure_probe_loop(benchmark::State& state, std::size_t expected_match_count, ProbeOnce probe_once) {
  // Nothing to assert: a wrong count is reported below, also without debug checks.
  if (probe_once() != expected_match_count) {
    state.SkipWithError("wrong match count: the table is broken");
    return;
  }
  for ([[maybe_unused]] const auto iteration : state) {
    std::size_t match_count = probe_once();
    benchmark::DoNotOptimize(match_count);
  }
  report_items(state, kProbeKeyCount);
}

//______________________________________________________________________________________________________________________
// Measure collecting a build side of `build_size` into tuple blocks, including the allocation and release of the
// blocks.
template <typename Tuple>
void measure_collect(benchmark::State& state, BuildSize build_size) {
  const BuildColumns columns = make_build_columns(get_build_count(build_size), 1, KeySpread::kAllNumbers);
  if (collect_tuples<Tuple>(columns).tuple_blocks.count_tuples() != columns.keys.size()) {
    state.SkipWithError("wrong tuple count: the tuple blocks are broken");
    return;
  }
  for ([[maybe_unused]] const auto iteration : state) {
    const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
    const CollectedBuildSide<Tuple>* build_side_address = &build_side;
    benchmark::DoNotOptimize(build_side_address);
    benchmark::ClobberMemory();
  }
  report_items(state, columns.keys.size());
}

//______________________________________________________________________________________________________________________
// Measure partitioning a collected build side of `build_size` and building the bucket table from it.
template <typename Tuple>
void measure_bucket_build(benchmark::State& state, BuildSize build_size) {
  const BuildColumns columns = make_build_columns(get_bucket_build_count<Tuple>(build_size), 1, KeySpread::kAllNumbers);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  const std::size_t tuple_count = columns.keys.size();
  WorkerTeam team{1};
  const auto build = [&] {
    return build_bucket_table<Tuple>(tuple_ranges, tuple_count, build_side.key_range.value(), team);
  };
  {
    const std::optional<BasicBucketTable<Tuple>> table = build();
    MatchLists<Tuple> matches{};
    if (!table.has_value() || probe_unique_keys(*table, get_key_column(columns), matches) != tuple_count) {
      state.SkipWithError("wrong match count: the table is broken");
      return;
    }
  }
  for ([[maybe_unused]] const auto iteration : state) {
    const std::optional<BasicBucketTable<Tuple>> table = build();
    const std::optional<BasicBucketTable<Tuple>>* table_address = &table;
    benchmark::DoNotOptimize(table_address);
    benchmark::ClobberMemory();
  }
  report_items(state, tuple_count);
}

//______________________________________________________________________________________________________________________
// Measure building the dense key table from a collected build side of `build_size`.
template <typename Tuple>
void measure_dense_build(benchmark::State& state, BuildSize build_size) {
  const BuildColumns columns = make_build_columns(get_build_count(build_size), 1, KeySpread::kSmallRange);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  const std::size_t tuple_count = columns.keys.size();
  const KeyRange key_range = build_side.key_range.value();
  if (!BasicDenseKeyTable<Tuple>::is_suited_for(key_range, tuple_count)) {
    state.SkipWithError("the extension would not use the dense key table for these keys");
    return;
  }
  WorkerTeam team{1};
  {
    const BasicDenseKeyTable<Tuple> table{tuple_ranges, tuple_count, key_range, team};
    MatchLists<Tuple> matches{};
    if (probe_unique_keys(table, get_key_column(columns), matches) != tuple_count) {
      state.SkipWithError("wrong match count: the table is broken");
      return;
    }
  }
  for ([[maybe_unused]] const auto iteration : state) {
    const BasicDenseKeyTable<Tuple> table{tuple_ranges, tuple_count, key_range, team};
    const BasicDenseKeyTable<Tuple>* table_address = &table;
    benchmark::DoNotOptimize(table_address);
    benchmark::ClobberMemory();
  }
  report_items(state, tuple_count);
}

//______________________________________________________________________________________________________________________
// Measure partitioning a build side of `build_size` with duplicate keys and building the unchained table from it.
template <typename Tuple>
void measure_unchained_build(benchmark::State& state, BuildSize build_size) {
  const BuildColumns columns =
      make_build_columns(get_build_count(build_size), kDuplicateMultiplicity, KeySpread::kAllNumbers);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  const std::size_t tuple_count = columns.keys.size();
  WorkerTeam team{1};
  const auto build = [&] {
    const BasicPartitionedBuildSide<Tuple> partitioned = partition_tuples<Tuple>(tuple_ranges, tuple_count, team);
    return BasicUnchainedHashTable<Tuple>{partitioned, team};
  };
  if (build().count_matches(columns.keys.front()) != kDuplicateMultiplicity) {
    state.SkipWithError("wrong match count: the table is broken");
    return;
  }
  for ([[maybe_unused]] const auto iteration : state) {
    const BasicUnchainedHashTable<Tuple> table = build();
    const BasicUnchainedHashTable<Tuple>* table_address = &table;
    benchmark::DoNotOptimize(table_address);
    benchmark::ClobberMemory();
  }
  report_items(state, tuple_count);
}

//______________________________________________________________________________________________________________________
// Measure probing a bucket table of `build_size` tuples.
template <typename Tuple>
void measure_bucket_probes(benchmark::State& state, BuildSize build_size, ProbeHits probe_hits) {
  const std::size_t tuple_count = get_bucket_build_count<Tuple>(build_size);
  const BuildColumns columns = make_build_columns(tuple_count, 1, KeySpread::kAllNumbers);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  WorkerTeam team{1};
  const std::optional<BasicBucketTable<Tuple>> table =
      build_bucket_table<Tuple>(tuple_ranges, tuple_count, build_side.key_range.value(), team);
  if (!table.has_value()) {
    state.SkipWithError("the bucket table was not built");
    return;
  }
  const std::vector<std::uint64_t> probe_column = make_probe_column(tuple_count, probe_hits, KeySpread::kAllNumbers);
  MatchLists<Tuple> matches{};
  measure_probe_loop(state, get_hit_count(probe_hits),
                     [&] { return probe_unique_keys(*table, probe_column, matches); });
}

//______________________________________________________________________________________________________________________
// Measure probing a dense key table of `build_size` tuples with unique keys.
template <typename Tuple>
void measure_dense_probes(benchmark::State& state, BuildSize build_size, ProbeHits probe_hits) {
  const std::size_t tuple_count = get_build_count(build_size);
  const BuildColumns columns = make_build_columns(tuple_count, 1, KeySpread::kSmallRange);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  WorkerTeam team{1};
  const BasicDenseKeyTable<Tuple> table{tuple_ranges, tuple_count, build_side.key_range.value(), team};
  const std::vector<std::uint64_t> probe_column = make_probe_column(tuple_count, probe_hits, KeySpread::kSmallRange);
  MatchLists<Tuple> matches{};
  measure_probe_loop(state, get_hit_count(probe_hits), [&] { return probe_unique_keys(table, probe_column, matches); });
}

//______________________________________________________________________________________________________________________
// Measure probing a dense key table of `build_size` tuples with duplicate keys.
template <typename Tuple>
void measure_dense_duplicate_probes(benchmark::State& state, BuildSize build_size) {
  const std::size_t tuple_count = get_build_count(build_size);
  const BuildColumns columns = make_build_columns(tuple_count, kDuplicateMultiplicity, KeySpread::kSmallRange);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  WorkerTeam team{1};
  const BasicDenseKeyTable<Tuple> table{tuple_ranges, tuple_count, build_side.key_range.value(), team};
  const std::vector<std::uint64_t> probe_column =
      make_probe_column(tuple_count / kDuplicateMultiplicity, ProbeHits::kAll, KeySpread::kSmallRange);
  MatchLists<Tuple> matches{};
  measure_probe_loop(state, kProbeKeyCount * kDuplicateMultiplicity,
                     [&] { return probe_duplicate_keys(table, probe_column, matches); });
}

//______________________________________________________________________________________________________________________
// Measure probing an unchained table of `build_size` tuples with duplicate keys.
template <typename Tuple>
void measure_unchained_duplicate_probes(benchmark::State& state, BuildSize build_size) {
  const std::size_t tuple_count = get_build_count(build_size);
  const BuildColumns columns = make_build_columns(tuple_count, kDuplicateMultiplicity, KeySpread::kAllNumbers);
  const CollectedBuildSide<Tuple> build_side = collect_tuples<Tuple>(columns);
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  WorkerTeam team{1};
  const BasicPartitionedBuildSide<Tuple> partitioned = partition_tuples<Tuple>(tuple_ranges, tuple_count, team);
  const BasicUnchainedHashTable<Tuple> table{partitioned, team};
  const std::vector<std::uint64_t> probe_column =
      make_probe_column(tuple_count / kDuplicateMultiplicity, ProbeHits::kAll, KeySpread::kAllNumbers);
  MatchLists<Tuple> matches{};
  measure_probe_loop(state, kProbeKeyCount * kDuplicateMultiplicity,
                     [&] { return probe_duplicate_keys(table, probe_column, matches); });
}

// The values of the three packed columns: a number below a million, a small signed number, and a date as `yyyymmdd`.
constexpr std::array<dse::ValueRange, kPackedColumnCount> kPackedRanges{
    dse::ValueRange{.smallest_value = 0, .span = 999'999},
    dse::ValueRange{.smallest_value = static_cast<std::uint64_t>(-100), .span = 200},
    dse::ValueRange{.smallest_value = 19'920'101, .span = 61'130}};

// Represents three value columns, the layout that packs them, and the narrow tuples that receive the words.
struct PackingCase {
  dse::PackedLayout layout;                                              // The places of the columns.
  std::array<std::vector<std::uint64_t>, kPackedColumnCount> columns{};  // The values of every column.
  std::vector<NarrowTuple> tuples{};                                     // One tuple per row.
};

//______________________________________________________________________________________________________________________
// Return the columns of `row_count` rows, not yet packed, or nothing if their values do not fit into one word.
std::optional<PackingCase> make_packing_case(std::size_t row_count) {
  // Nothing to assert: every number of rows is legal.
  const std::array<std::optional<dse::ValueRange>, kPackedColumnCount> ranges{
      std::get<0>(kPackedRanges), std::get<1>(kPackedRanges), std::get<2>(kPackedRanges)};
  const auto layout = dse::PackedLayout::try_create(ranges);
  if (!layout.has_value()) {
    return std::nullopt;
  }
  PackingCase packing_case{.layout = *layout, .tuples = std::vector<NarrowTuple>(row_count)};
  std::mt19937_64 random_engine{kSeed};
  for (auto&& [column, range] : std::views::zip(packing_case.columns, kPackedRanges)) {
    std::uniform_int_distribution<std::uint64_t> pick_distance{0, range.span};
    for ([[maybe_unused]] const std::size_t row_index : std::views::iota(std::size_t{0}, row_count)) {
      column.push_back(range.smallest_value + pick_distance(random_engine));
    }
  }
  return packing_case;
}

//______________________________________________________________________________________________________________________
// Write the columns of `packing_case` into its tuples chunk by chunk, as `write_packed_values` of the extension does,
// and return whether every value lies in its range. Since E104 the range is checked once per column and chunk instead
// of once per value.
bool pack_columns(PackingCase& packing_case) {
  // Nothing to assert: the case has one column per place of the layout by construction.
  bool are_all_in_range = true;
  const std::span<NarrowTuple> tuples{packing_case.tuples};
  for (const std::size_t first_row : std::views::iota(std::size_t{0}, tuples.size()) | std::views::stride(kChunkRows)) {
    const std::span<NarrowTuple> chunk = tuples.subspan(first_row, std::min(kChunkRows, tuples.size() - first_row));
    for (NarrowTuple& tuple : chunk) {
      tuple.payload = Payload{};
    }
    for (auto&& [place, column] : std::views::zip(packing_case.layout.get_columns(), packing_case.columns)) {
      // One check per column and chunk: if the largest distance is inside of the range, all are.
      std::uint64_t largest_distance = 0;
      for (auto&& [tuple, value] : std::views::zip(chunk, std::span{column}.subspan(first_row, chunk.size()))) {
        const std::uint64_t distance = place.measure_distance(value);
        largest_distance = std::max(largest_distance, distance);
        tuple.payload.bits |= place.encode_distance(distance);
      }
      are_all_in_range = are_all_in_range && place.contains_distance(largest_distance);
    }
  }
  return are_all_in_range;
}

//______________________________________________________________________________________________________________________
// Measure packing three values per row into the word of a narrow tuple.
void measure_packing(benchmark::State& state, BuildSize build_size) {
  std::optional<PackingCase> packing_case = make_packing_case(get_build_count(build_size));
  if (!packing_case.has_value() || !pack_columns(*packing_case)) {
    state.SkipWithError("the values do not fit into one word");
    return;
  }
  benchmark::DoNotOptimize(packing_case->tuples.data());  // The words escape, so every write of them must happen.
  for ([[maybe_unused]] const auto iteration : state) {
    bool are_all_in_range = pack_columns(*packing_case);
    benchmark::DoNotOptimize(are_all_in_range);
    benchmark::ClobberMemory();
  }
  report_items(state, packing_case->tuples.size());
}

//______________________________________________________________________________________________________________________
// Read the values of one column from `words` into `values`, as `read_packed_values` of the extension does for a column
// without NULL. Until E104 this also tested every word for NULL, which the extension now does only for a column that
// holds NULL (`visit_nulls`): the case `unpack_values` measures less work than before, so its change there is not a
// pure speedup of the same work.
void unpack_column(std::span<const std::uint64_t> words, const dse::PackedColumn& place,
                   std::span<std::uint64_t> values) {
  assert(words.size() <= values.size() && "The values of all words must fit into the list.");
  place.decode_values(words, values.first(words.size()));  // The columns of the case hold no NULL.
}

//______________________________________________________________________________________________________________________
// Return whether reading the words of `packing_case`, which are `words`, gives back the values of every column.
bool is_unpacking_correct(const PackingCase& packing_case, std::span<const std::uint64_t> words) {
  assert(words.size() == packing_case.tuples.size() && "There is one word per row.");
  std::vector<std::uint64_t> values(words.size());
  for (auto&& [place, column] : std::views::zip(packing_case.layout.get_columns(), packing_case.columns)) {
    unpack_column(words, place, values);
    if (!std::ranges::equal(values, column)) {
      return false;
    }
  }
  return true;
}

//______________________________________________________________________________________________________________________
// Measure reading three values per row back from the packed words, one chunk of matches at a time.
void measure_unpacking(benchmark::State& state, BuildSize build_size) {
  std::optional<PackingCase> packing_case = make_packing_case(get_build_count(build_size));
  if (!packing_case.has_value() || !pack_columns(*packing_case)) {
    state.SkipWithError("the values do not fit into one word");
    return;
  }
  std::vector<std::uint64_t> words(packing_case->tuples.size());
  std::ranges::transform(packing_case->tuples, words.begin(),
                         [](const NarrowTuple& tuple) { return tuple.payload.bits; });
  if (!is_unpacking_correct(*packing_case, words)) {
    state.SkipWithError("wrong value: the packing is broken");
    return;
  }
  std::vector<std::uint64_t> chunk_values(kChunkRows);
  benchmark::DoNotOptimize(chunk_values.data());  // The values escape, so every write of them must happen.
  for ([[maybe_unused]] const auto iteration : state) {
    for (const std::size_t first_row :
         std::views::iota(std::size_t{0}, words.size()) | std::views::stride(kChunkRows)) {
      const std::span<const std::uint64_t> chunk_words =
          std::span{words}.subspan(first_row, std::min(kChunkRows, words.size() - first_row));
      for (const dse::PackedColumn& place : packing_case->layout.get_columns()) {
        unpack_column(chunk_words, place, chunk_values);
        benchmark::ClobberMemory();  // Every column overwrites the list, and every write must happen.
      }
    }
  }
  report_items(state, words.size());
}

// The registered cases, one plain function per operation and tuple width, as in `micro_bench.cpp`.

void collect_narrow(benchmark::State& state, BuildSize size) { measure_collect<NarrowTuple>(state, size); }
void collect_wide(benchmark::State& state, BuildSize size) { measure_collect<WideTuple>(state, size); }
void build_bucket_narrow(benchmark::State& state, BuildSize size) { measure_bucket_build<NarrowTuple>(state, size); }
void build_bucket_wide(benchmark::State& state, BuildSize size) { measure_bucket_build<WideTuple>(state, size); }
void build_dense_narrow(benchmark::State& state, BuildSize size) { measure_dense_build<NarrowTuple>(state, size); }
void build_dense_wide(benchmark::State& state, BuildSize size) { measure_dense_build<WideTuple>(state, size); }
void build_unchained_narrow(benchmark::State& state, BuildSize size) {
  measure_unchained_build<NarrowTuple>(state, size);
}
void build_unchained_wide(benchmark::State& state, BuildSize size) { measure_unchained_build<WideTuple>(state, size); }
void probe_bucket_narrow(benchmark::State& state, BuildSize size, ProbeHits hits) {
  measure_bucket_probes<NarrowTuple>(state, size, hits);
}
void probe_bucket_wide(benchmark::State& state, BuildSize size, ProbeHits hits) {
  measure_bucket_probes<WideTuple>(state, size, hits);
}
void probe_dense_narrow(benchmark::State& state, BuildSize size, ProbeHits hits) {
  measure_dense_probes<NarrowTuple>(state, size, hits);
}
void probe_dense_wide(benchmark::State& state, BuildSize size, ProbeHits hits) {
  measure_dense_probes<WideTuple>(state, size, hits);
}
void probe_dense_duplicates_narrow(benchmark::State& state, BuildSize size) {
  measure_dense_duplicate_probes<NarrowTuple>(state, size);
}
void probe_dense_duplicates_wide(benchmark::State& state, BuildSize size) {
  measure_dense_duplicate_probes<WideTuple>(state, size);
}
void probe_unchained_duplicates_narrow(benchmark::State& state, BuildSize size) {
  measure_unchained_duplicate_probes<NarrowTuple>(state, size);
}
void probe_unchained_duplicates_wide(benchmark::State& state, BuildSize size) {
  measure_unchained_duplicate_probes<WideTuple>(state, size);
}
void pack_values(benchmark::State& state, BuildSize size) { measure_packing(state, size); }
void unpack_values(benchmark::State& state, BuildSize size) { measure_unpacking(state, size); }

}  // namespace

// Register the case `function` for both build sizes.
#define DSE_BUILD_CASES(function)                                                      \
  BENCHMARK_CAPTURE(function, in_l2, BuildSize::kInL2)->Unit(benchmark::kMicrosecond); \
  BENCHMARK_CAPTURE(function, beyond_l2, BuildSize::kBeyondL2)->Unit(benchmark::kMicrosecond)

// Register the probe case `function` for both build sizes and both shares of matching keys.
#define DSE_PROBE_CASES(function)                                                                                   \
  BENCHMARK_CAPTURE(function, in_l2_hit_all, BuildSize::kInL2, ProbeHits::kAll)->Unit(benchmark::kMicrosecond);     \
  BENCHMARK_CAPTURE(function, in_l2_hit_tenth, BuildSize::kInL2, ProbeHits::kTenth)->Unit(benchmark::kMicrosecond); \
  BENCHMARK_CAPTURE(function, beyond_l2_hit_all, BuildSize::kBeyondL2, ProbeHits::kAll)                             \
      ->Unit(benchmark::kMicrosecond);                                                                              \
  BENCHMARK_CAPTURE(function, beyond_l2_hit_tenth, BuildSize::kBeyondL2, ProbeHits::kTenth)                         \
      ->Unit(benchmark::kMicrosecond)

DSE_BUILD_CASES(collect_narrow);
DSE_BUILD_CASES(collect_wide);
DSE_BUILD_CASES(build_bucket_narrow);
DSE_BUILD_CASES(build_bucket_wide);
DSE_BUILD_CASES(build_dense_narrow);
DSE_BUILD_CASES(build_dense_wide);
DSE_BUILD_CASES(build_unchained_narrow);
DSE_BUILD_CASES(build_unchained_wide);
DSE_PROBE_CASES(probe_bucket_narrow);
DSE_PROBE_CASES(probe_bucket_wide);
DSE_PROBE_CASES(probe_dense_narrow);
DSE_PROBE_CASES(probe_dense_wide);
DSE_BUILD_CASES(probe_dense_duplicates_narrow);
DSE_BUILD_CASES(probe_dense_duplicates_wide);
DSE_BUILD_CASES(probe_unchained_duplicates_narrow);
DSE_BUILD_CASES(probe_unchained_duplicates_wide);
DSE_BUILD_CASES(pack_values);
DSE_BUILD_CASES(unpack_values);
