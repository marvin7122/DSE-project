#include "physical_unchained_join.h"

#include <algorithm>   // std::min, std::ranges::move, std::ranges::transform
#include <array>       // std::array
#include <bit>         // std::bit_cast
#include <cassert>     // assert
#include <concepts>    // std::same_as
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint64_t, std::uintptr_t
#include <expected>    // std::expected
#include <functional>  // std::plus
#include <iterator>    // std::back_inserter
#include <mutex>       // std::mutex, std::scoped_lock
#include <numeric>     // std::transform_reduce
#include <optional>    // std::optional
#include <ranges>      // std::views::iota, std::views::zip
#include <span>        // std::span
#include <string>      // std::to_string
#include <utility>     // std::move
#include <variant>     // std::get, std::holds_alternative, std::monostate
#include <vector>      // std::vector

#include "build_team.h"                                       // dse::make_build_team
#include "dense_key_table.h"                                  // dse::BasicDenseKeyTable, dse::KeyRange
#include "duckdb/common/enums/memory_tag.hpp"                 // duckdb::MemoryTag
#include "duckdb/common/types/row/tuple_data_collection.hpp"  // duckdb::TupleDataCollection
#include "duckdb/execution/physical_plan_generator.hpp"       // duckdb::PhysicalPlanGenerator
#include "join_table.h"                                       // dse::JoinTable, dse::build_table
#include "join_tuple.h"                                       // dse::ProbeTuple, dse::collect_values
#include "key_packing.h"                                      // dse::KeyColumn, dse::PackedKeys
#include "key_types.h"     // dse::NarrowTuple, dse::WideTuple, dse::call_with_key_type
#include "row_numbers.h"   // dse::RowNumberCursor, dse::RowNumberPlace, dse::RowSegments
#include "row_storage.h"   // dse::RowsOfThread, dse::gather_rows, dse::make_row_layout
#include "scan_filters.h"  // dse::push_scan_filters
#include "tuple_blocks.h"  // dse::TupleBlocks
#include "tuple_values.h"  // dse::TuplePosition, dse::mark_nulls, dse::write_packed_values and the other functions
#include "worker_team.h"   // dse::WorkerTeam

namespace dse {

namespace {

// The most values of build columns that a build tuple can hold.
constexpr std::size_t kLargestValueCount = 3;

// The number of values that a build tuple of the type `Tuple` holds.
template <typename Tuple>
constexpr std::size_t kValueCount = BasicDenseKeyTable<Tuple>::kValueCount;
static_assert(kValueCount<NarrowTuple> == 1 && kValueCount<WideTuple> == kLargestValueCount,
              "The larger tuple must have a place for every value.");

// An inner join keeps integers beside the row number only if DuckDB expects at least this many build rows. Below it,
// the stored rows stay in the second-level cache of a core (1 MiB, rows of about 32 bytes), where reading integers from
// them costs about as little as from the tuple, so that finding the row from its number is pure extra work.
// Evidence: research/experiments/125-integers-beside-text/.
constexpr duckdb::idx_t kSmallestNumberedBuild = 32768;

// The capacity of a block of build tuples: at least the rows of one chunk, and small enough that many workers share the
// blocks evenly.
static_assert(TupleBlocks<WideTuple>::kSmallBlockTuples >= STANDARD_VECTOR_SIZE,
              "The tuples of one chunk must fit into one block.");

//______________________________________________________________________________________
// Call `on_key(row_index, key)` for every row of `key_column` whose key is not NULL, for a column of the C++ type `T`.
template <typename T, typename OnKey>
void visit_typed_keys(const duckdb::UnifiedVectorFormat& key_column, std::size_t row_count, OnKey on_key) {
  // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
  const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(key_column);
  for (const std::size_t row_index : std::views::iota(std::size_t{0}, row_count)) {
    const duckdb::idx_t value_index = key_column.sel->get_index(row_index);
    if (key_column.validity.RowIsValid(value_index)) {
      // Both sides have the same type, so that equal values have equal bits after the conversion.
      on_key(row_index, JoinKey{static_cast<std::uint64_t>(
                            values[value_index])});  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
  }
}

//______________________________________________________________________________________
// Call `on_key(row_index, key)` for every row of `chunk` whose key in column `key_column_index` is not NULL.
// Requires: the type of the column is supported.
template <typename OnKey>
void visit_keys(duckdb::DataChunk& chunk, duckdb::idx_t key_column_index, OnKey on_key) {
  duckdb::UnifiedVectorFormat key_column{};
  chunk.data[key_column_index].ToUnifiedFormat(key_column);
  call_with_key_type(chunk.data[key_column_index].GetType().InternalType(),
                     [&]<typename T>() { visit_typed_keys<T>(key_column, chunk.size(), on_key); });
}

//______________________________________________________________________________________
// Represents the numbered rows of a build side whose payloads hold row numbers.
struct NumberedRows {
  NumberedRows(std::size_t row_width, RowNumberPlace number_place) : segments{row_width}, place{number_place} {}

  RowSegments segments;  // Where the rows with these numbers are.
  RowNumberPlace place;  // Where the number is in a payload.
};

//______________________________________________________________________________________
// Call `on_key(row_index, key)` for every row of `chunk` that can have a match. `side` selects the key columns of the
// probe or the build side. `packed_keys` is overwritten if there are several key columns.
template <typename OnKey>
void visit_join_keys(duckdb::DataChunk& chunk, std::span<const KeyColumn> key_columns, duckdb::idx_t KeyColumn::*side,
                     PackedKeys& packed_keys, OnKey on_key) {
  assert(!key_columns.empty() && "A join on keys needs a key column.");
  if (key_columns.size() == 1) {
    visit_keys(chunk, key_columns.front().*side, on_key);
  } else {
    packed_keys.read_chunk(chunk, key_columns, side);
    packed_keys.visit(on_key);
  }
}

// Represents the build side after all threads have finished, and before that the parts of the finished threads.
template <typename Tuple>
struct BuildSideState : public duckdb::GlobalSinkState {
  std::mutex mutex{};  // Protects the other members until `Finalize`.
  std::optional<duckdb::TupleDataCollection>
      rows{};                                   // The pinned rows of the build side; empty if they have no column.
  std::optional<NumberedRows> numbered_rows{};  // Empty if payloads hold the addresses of rows.
  TupleBlocks<Tuple> tuple_blocks{};            // The build tuples of all finished threads.
  std::optional<KeyRange> key_range{};          // The range of the keys of all tuples; empty if there is none.
  // `null_positions[v]` = the tuples whose value `v` is NULL.
  std::array<std::vector<TuplePosition>, kValueCount<Tuple>> null_positions{};
  // `packed_nulls[c]` = whether a tuple holds NULL in column `c` of the packed layout.
  std::array<NullPresence, kLargestPackedColumnCount> packed_nulls{};
  // `null_markers[v]` = the number that stands for NULL in value `v`, if a tuple has NULL there.
  std::array<std::optional<Payload>, kValueCount<Tuple>> null_markers{};
  duckdb::unique_ptr<duckdb::JoinFilterGlobalState> filter_state{};  // The key range; null if no scan can be filtered.
  std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> key_bitmaps{};  // The bitmaps that the scans refer to.
  JoinTable<Tuple> table{};                                                  // The table; `Finalize` builds it.

  //______________________________________________________________________________________
  // Construct an empty build side for rows with columns of the types `row_types`, or without rows if there is none.
  BuildSideState(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& row_types) {
    if (!row_types.empty()) {
      rows.emplace(context, make_row_layout(row_types), duckdb::MemoryTag::HASH_TABLE);
    }
  }
};

// Represents the part of the build side that one thread has read.
template <typename Tuple>
struct BuildPartState : public duckdb::LocalSinkState {
  std::optional<RowsOfThread> stored_rows{};  // The rows; empty if they have no column.
  RowNumberCursor row_numbers{};              // The numbers of these rows, if they have numbers.
  TupleBlocks<Tuple> tuple_blocks{};          // One tuple per row.
  std::optional<KeyRange> key_range{};        // The range of the keys of all tuples; empty if there is none.
  // `null_positions[v]` = the tuples whose value `v` is NULL.
  std::array<std::vector<TuplePosition>, kValueCount<Tuple>> null_positions{};
  // `packed_nulls[c]` = whether a tuple holds NULL in column `c` of the packed layout.
  std::array<NullPresence, kLargestPackedColumnCount> packed_nulls{};
  PackedKeys packed_keys{};  // The keys of the current chunk if there are several key columns.
  // Holds the keys of the current chunk that are not NULL, at the front; the rest of the list is unused.
  std::vector<JoinKey> chunk_keys = std::vector<JoinKey>(STANDARD_VECTOR_SIZE);
  duckdb::SelectionVector chunk_rows{STANDARD_VECTOR_SIZE};         // `chunk_rows[i]` = the row of `chunk_keys[i]`.
  duckdb::unique_ptr<duckdb::JoinFilterLocalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::DataChunk key_chunk{};                                    // The key columns of the current chunk.

  //______________________________________________________________________________________
  // Construct an empty part for rows with columns of the types `row_types`, or without rows if there is none.
  BuildPartState(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& row_types) {
    if (!row_types.empty()) {
      stored_rows.emplace(context, row_types);
    }
  }
};

// Represents the progress of one thread on the probe side.
template <typename Tuple>
struct ProbeState : public duckdb::CachingOperatorState {
  std::vector<ProbeTuple> probe_tuples{};     // The keys of the current chunk; the payload is the row in the chunk.
  PackedKeys packed_keys{};                   // The same if there are several key columns.
  std::vector<duckdb::sel_t> matched_rows{};  // `matched_rows[m]` = the probe row of match `m`.
  // `matched_values[v][m]` = value `v` of the build tuple of match `m`.
  std::array<std::vector<std::uint64_t>, kValueCount<Tuple>> matched_values{};
  std::size_t match_count{0};                                  // The number of matches; the lists can be longer.
  std::size_t returned_match_count{0};                         // The number of matches that were already returned.
  bool has_probed_chunk{false};                                // Whether the matches belong to the current chunk.
  AdaptiveFilterChoice filter_choice{};                        // How this thread probes a bucket table.
  duckdb::Vector row_addresses{duckdb::LogicalType::POINTER};  // The addresses for one output chunk.
  std::vector<std::uint64_t> numbered_addresses{};             // The addresses of the row numbers of one output chunk.
};

//______________________________________________________________________________________
// Set the payload of tuple `i` of `tuples` to refer to the row at `row_addresses[i]`: to its address, or, with
// `numbered_rows`, to its number above the packed values. `row_numbers` numbers the rows of this thread.
template <typename Tuple>
void refer_to_rows(std::span<Tuple> tuples, std::span<const duckdb::data_ptr_t> row_addresses,
                   std::optional<NumberedRows>& numbered_rows, RowNumberCursor& row_numbers) {
  assert(tuples.size() == row_addresses.size() && "Every tuple needs one row.");
  if (!numbered_rows.has_value()) {
    for (const auto& [tuple, row_address] : std::views::zip(tuples, row_addresses)) {
      tuple.payload = Payload{std::bit_cast<std::uintptr_t>(row_address)};
    }
    return;
  }
  const RowNumberPlace place = numbered_rows->place;
  for (const auto& [tuple, row_address] : std::views::zip(tuples, row_addresses)) {
    const std::uint64_t row_number =
        row_numbers.number_row(std::bit_cast<std::uintptr_t>(row_address), numbered_rows->segments);
    // The planner's bound of the build rows guarantees this; a wrong one must not change the packed values.
    if (!place.can_hold(row_number)) {
      throw duckdb::InvalidInputException(
          "unchained join: the build side has more rows than the planner's bound, so a row number does not fit");
    }
    // The packed values are already in the lower bits.
    tuple.payload.bits |= place.encode(row_number);
  }
}

//______________________________________________________________________________________
// Return the addresses of the rows that `payloads` refer to. With `numbered_rows` the payloads hold row numbers, and
// `addresses` receives the result.
std::span<const std::uint64_t> find_row_addresses(std::span<const std::uint64_t> payloads,
                                                  const std::optional<NumberedRows>& numbered_rows,
                                                  std::vector<std::uint64_t>& addresses) {
  // Every payload and every `addresses` are allowed.
  if (!numbered_rows.has_value()) {
    return payloads;
  }
  addresses.resize(payloads.size());
  numbered_rows->segments.read_addresses(payloads, numbered_rows->place, addresses);
  return addresses;
}

//______________________________________________________________________________________
// Extend `key_range`, which is empty if there was no key yet, by the keys of `other`.
void extend_key_range(std::optional<KeyRange>& key_range, const KeyRange& other) {
  if (key_range.has_value()) {
    key_range->extend_by(other);
  } else {
    key_range = other;
  }
}

//______________________________________________________________________________________
// Return whether a join of the type `join_type` finds at most one match per probe row in `table`, in the order of the
// rows, with `find_unique_matches`.
template <typename Tuple>
bool has_unique_matches(const JoinTable<Tuple>& table, duckdb::JoinType join_type) {
  return std::holds_alternative<BasicBucketTable<Tuple>>(table) ||
         (std::holds_alternative<BasicDenseKeyTable<Tuple>>(table) &&
          (join_type == duckdb::JoinType::SEMI || std::get<BasicDenseKeyTable<Tuple>>(table).has_unique_keys()));
}

//______________________________________________________________________________________
// Replace the matches in `state` by the matches of the keys of `input` in `table`, at most one per row. A semi join
// gets only the rows and no values. Requires: `has_unique_matches` is true for the table and the join type.
template <typename Tuple, typename Table>
void find_unique_matches(const Table& table, duckdb::DataChunk& input, std::span<const KeyColumn> key_columns,
                         duckdb::JoinType join_type, ProbeState<Tuple>& state) {
  state.matched_rows.resize(STANDARD_VECTOR_SIZE);
  std::array<std::span<std::uint64_t>, kValueCount<Tuple>> matched_values{};
  for (auto [value_list, value_span] : std::views::zip(state.matched_values, matched_values)) {
    value_list.resize(STANDARD_VECTOR_SIZE);
    value_span = value_list;
  }
  state.returned_match_count = 0;
  const auto find_matches = [&](auto get_key) {
    if constexpr (std::same_as<Table, BasicDenseKeyTable<Tuple>>) {
      if (join_type == duckdb::JoinType::SEMI) {
        state.match_count =
            table.find_present_keys(input.size(), get_key, state.matched_rows, std::span{matched_values.front()});
        return;
      }
    }
    if constexpr (std::same_as<Table, BasicBucketTable<Tuple>>) {
      state.match_count =
          table.find_unique_matches(input.size(), get_key, state.matched_rows, matched_values, state.filter_choice);
    } else {
      state.match_count = table.find_unique_matches(input.size(), get_key, state.matched_rows, matched_values);
    }
  };
  if (key_columns.size() > 1) {
    state.packed_keys.read_chunk(input, key_columns, &KeyColumn::probe_column);
    find_matches([&state, absent_key = table.get_absent_key()](std::size_t row_index) {
      return state.packed_keys.get_key_or(row_index, absent_key);
    });
    return;
  }

  duckdb::UnifiedVectorFormat key_column{};
  input.data[key_columns.front().probe_column].ToUnifiedFormat(key_column);
  call_with_key_type(input.data[key_columns.front().probe_column].GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(key_column);
    const auto read_key = [values](std::size_t value_index) {
      return JoinKey{
          static_cast<std::uint64_t>(values[value_index])};  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    };
    // The compiler does not separate the cases by itself: a column with NULL, one with a list of rows, and a plain one.
    if (key_column.validity.CanHaveNull()) {
      find_matches([&](std::size_t row_index) {
        const duckdb::idx_t value_index = key_column.sel->get_index(row_index);
        // NULL has no match, just like a key that no build tuple has.
        return key_column.validity.RowIsValid(value_index) ? read_key(value_index) : table.get_absent_key();
      });
    } else if (key_column.sel->IsSet()) {
      find_matches([&](std::size_t row_index) { return read_key(key_column.sel->get_index(row_index)); });
    } else {
      find_matches(read_key);
    }
  });
}

// Represents the match lists of a `ProbeState` for writing, until the lists grow.
template <typename Tuple>
struct MatchSpans {
  std::span<duckdb::sel_t> rows;                                      // The probe rows of the matches.
  std::array<std::span<std::uint64_t>, kValueCount<Tuple>> values{};  // The values of the build tuples.
};

//______________________________________________________________________________________
// Return the whole match lists of `state`.
template <typename Tuple>
MatchSpans<Tuple> get_match_spans(ProbeState<Tuple>& state) {
  MatchSpans<Tuple> spans{.rows = state.matched_rows};
  std::ranges::copy(state.matched_values, spans.values.begin());
  return spans;
}

//______________________________________________________________________________________
// Double the length of all match lists of `state`, to at least one chunk. The stored matches stay.
template <typename Tuple>
void grow_match_lists(ProbeState<Tuple>& state) {
  const std::size_t new_length =
      std::max(2 * state.matched_rows.size(), static_cast<std::size_t>(STANDARD_VECTOR_SIZE));
  state.matched_rows.resize(new_length);
  std::ranges::for_each(state.matched_values, [new_length](auto& value_list) { value_list.resize(new_length); });
}

// Represents the match lists of an inner join, which hold every match.
struct ListEveryMatch {};

// Represents the match lists of a semi join, which hold the first match of each probe row.
struct ListFirstMatchOfEachRow {};

// The kinds of match lists that the probe fills.
template <typename T>
concept MatchListKind = std::same_as<T, ListEveryMatch> || std::same_as<T, ListFirstMatchOfEachRow>;

//______________________________________________________________________________________
// Replace the matches in `state` by the matches of `state.probe_tuples` in `table`, listed as `Kind` says. Requires:
// `table` is built, and no match of the current chunk was returned yet.
//
// Optimization E115: the kind of list is a template parameter, so the loop over the matches of an inner join holds no
// test of the join type, and the function is compiled the same whatever its caller holds: it is not inlined, and every
// call inside it is (`noinline`, `flatten`). Both are needed: with `noinline` alone the compiler stopped inlining the
// call for each match, and `sparse_duplicates` took 1.14 of its earlier time with 1 thread, against 0.91 with both.
// Source: the diagnosis in research/experiments/113-filter-repaired/.
// Evidence: research/experiments/115-compile-time-join-type/.
template <MatchListKind Kind, typename Tuple, typename Table>
  requires std::same_as<Table, BasicDenseKeyTable<Tuple>> || std::same_as<Table, BasicUnchainedHashTable<Tuple>>
[[gnu::noinline, gnu::flatten]] void list_matches(const Table& table, ProbeState<Tuple>& state) {
  assert(state.returned_match_count == 0 && "list_matches() would replace matches of which a part was returned.");
  using Values = BasicDenseKeyTable<Tuple>::Values;
  // Optimization E089: all lists have the same length, which is checked once per match, and `match_count` says how many
  // matches they hold. `push_back` would check and write the size of every list.
  // Evidence: research/experiments/089-match-lists/.
  if (state.matched_rows.empty()) {
    grow_match_lists(state);
  }
  std::size_t match_count = 0;
  MatchSpans<Tuple> spans = get_match_spans(state);
  const auto append_match = [&state, &match_count, &spans](const ProbeTuple& probe_tuple, const Values& build_values) {
    const auto row = static_cast<duckdb::sel_t>(probe_tuple.payload.bits);
    if constexpr (std::same_as<Kind, ListFirstMatchOfEachRow>) {
      // The matches of a row follow each other.
      if (match_count > 0 && spans.rows[match_count - 1] == row) {
        return;
      }
    }
    if (match_count == spans.rows.size()) [[unlikely]] {
      grow_match_lists(state);
      spans = get_match_spans(state);
    }
    spans.rows[match_count] = row;
    for (const auto& [value_span, value] : std::views::zip(spans.values, build_values)) {
      value_span[match_count] = value;
    }
    ++match_count;
  };
  if constexpr (std::same_as<Table, BasicDenseKeyTable<Tuple>>) {
    table.for_each_match_batched(state.probe_tuples, append_match);
  } else {
    table.for_each_tuple_match_batched(state.probe_tuples,
                                       [&append_match](const ProbeTuple& probe_tuple, const Tuple& build_tuple) {
                                         append_match(probe_tuple, collect_values(build_tuple));
                                       });
  }
  state.match_count = match_count;
}

//______________________________________________________________________________________
// Replace the matches in `state` by all matches of the keys of `input` in `table`. Requires: `table` is built.
template <typename Tuple>
void probe_chunk(const JoinTable<Tuple>& table, duckdb::DataChunk& input, std::span<const KeyColumn> key_columns,
                 duckdb::JoinType join_type, ProbeState<Tuple>& state) {
  if (has_unique_matches(table, join_type)) {
    if (std::holds_alternative<BasicBucketTable<Tuple>>(table)) {
      find_unique_matches(std::get<BasicBucketTable<Tuple>>(table), input, key_columns, join_type, state);
    } else {
      find_unique_matches(std::get<BasicDenseKeyTable<Tuple>>(table), input, key_columns, join_type, state);
    }
    return;
  }
  state.returned_match_count = 0;
  // Optimization E113: the keys are written by index. `push_back` was inlined only as long as the compiler's budget for
  // this translation unit lasted, and a call of it per key costs 4 to 6 % of the instructions of such a join.
  // Evidence: research/experiments/111-filter-cost-diagnosis/, research/experiments/113-filter-repaired/,
  // research/experiments/120-bucket-filter-judged/.
  state.probe_tuples.resize(input.size());  // One place per row; the rows with a NULL key leave theirs unused.
  const std::span<ProbeTuple> probe_tuples{state.probe_tuples};
  std::size_t key_count = 0;
  visit_join_keys(input, key_columns, &KeyColumn::probe_column, state.packed_keys,
                  [probe_tuples, &key_count](std::size_t row_index, JoinKey key) {
                    probe_tuples[key_count] = ProbeTuple{.key = key, .payload = Payload{row_index}};
                    ++key_count;
                  });
  state.probe_tuples.resize(key_count);
  if (std::holds_alternative<BasicDenseKeyTable<Tuple>>(table)) {
    assert(join_type != duckdb::JoinType::SEMI &&
           "A semi join reaches a dense table through `find_unique_matches`, see `has_unique_matches`.");
    list_matches<ListEveryMatch>(std::get<BasicDenseKeyTable<Tuple>>(table), state);
  } else if (join_type == duckdb::JoinType::SEMI) {
    list_matches<ListFirstMatchOfEachRow>(std::get<BasicUnchainedHashTable<Tuple>>(table), state);
  } else {
    list_matches<ListEveryMatch>(std::get<BasicUnchainedHashTable<Tuple>>(table), state);
  }
}

//______________________________________________________________________________________
// Return the places of `value_columns` in one payload, or nothing if they need more than one. `build_ranges` as in
// `plan_unchained_join`.
std::optional<PackedLayout> choose_packed_layout(const duckdb::vector<ValueColumn>& value_columns,
                                                 const std::vector<std::optional<ValueRange>>& build_ranges) {
  std::vector<std::optional<ValueRange>> value_ranges{};
  std::ranges::transform(value_columns, std::back_inserter(value_ranges), [&build_ranges](const ValueColumn& column) {
    return column.input_column < build_ranges.size() ? build_ranges[column.input_column] : std::nullopt;
  });
  const std::expected<PackedLayout, PackingRejection> layout = PackedLayout::try_create(value_ranges);
  return layout.has_value() ? std::optional{*layout} : std::nullopt;
}

//______________________________________________________________________________________
// Add `column` to the columns that the stored rows of `build_output` hold; `build_types` as in `split_build_output`.
void store_in_row(BuildOutput& build_output, const ValueColumn& column,
                  const duckdb::vector<duckdb::LogicalType>& build_types) {
  build_output.row_input_columns.push_back(column.input_column);
  build_output.row_output_columns.push_back(column.output_column);
  build_output.row_types.push_back(build_types[column.input_column]);
}

//______________________________________________________________________________________
// For a join whose `value_columns` do not all fit into the tuple: if one of them does not fit into a payload at all,
// keep up to three integers packed beside the number of the row, as far as their bits leave room for the numbers of
// `row_bound` rows, and move the other columns into the rows. Return whether this moved the columns; if not,
// `build_output` is unchanged. `build_types` and `build_statistics` as in `split_build_output`.
bool try_split_beside_row_number(BuildOutput& build_output, const duckdb::vector<duckdb::LogicalType>& build_types,
                                 const BuildStatistics& build_statistics) {
  const bool has_other_column =
      std::ranges::any_of(build_output.value_columns, [&build_types](const ValueColumn& column) {
        return !fits_into_payload(build_types[column.input_column].InternalType());
      });
  if (!has_other_column || !build_statistics.row_bound.has_value()) {
    return false;
  }
  duckdb::vector<ValueColumn> packed_columns{};
  duckdb::vector<ValueColumn> stored_columns{};
  std::vector<std::optional<ValueRange>> packed_ranges{};
  std::optional<PackedLayout> packed_layout{};
  std::optional<RowNumberPlace> row_number_place{};
  for (const ValueColumn& column : build_output.value_columns) {
    if (column.input_column < build_statistics.ranges.size()) {
      packed_ranges.push_back(build_statistics.ranges[column.input_column]);
      const std::expected<PackedLayout, PackingRejection> layout = PackedLayout::try_create(packed_ranges);
      if (layout.has_value()) {
        const std::optional<RowNumberPlace> place =
            RowNumberPlace::try_create(layout->get_bit_count(), *build_statistics.row_bound);
        if (place.has_value()) {
          packed_columns.push_back(column);
          packed_layout = *layout;
          row_number_place = place;
          continue;
        }
      }
      packed_ranges.pop_back();
    }
    stored_columns.push_back(column);
  }
  if (packed_columns.empty()) {
    return false;
  }
  build_output.value_columns = std::move(packed_columns);
  build_output.packed_layout = packed_layout;
  build_output.row_number_place = row_number_place;
  for (const ValueColumn& column : stored_columns) {
    store_in_row(build_output, column, build_types);
  }
  return true;
}

//______________________________________________________________________________________
// Return where the build columns of a join with `join_columns` come from; `build_types` are the types of all columns of
// the build side, and `build_statistics` what is known about its rows. `is_numbering_worth_it` says whether the join
// may keep integers beside the number of a stored row.
BuildOutput split_build_output(const JoinColumns& join_columns, const duckdb::vector<duckdb::LogicalType>& build_types,
                               const BuildStatistics& build_statistics, bool is_numbering_worth_it) {
  BuildOutput build_output{};
  duckdb::idx_t output_column = join_columns.probe_output_columns.size();
  for (const duckdb::idx_t input_column : join_columns.build_output_columns) {
    const auto key_column = std::ranges::find(join_columns.key_columns, input_column, &KeyColumn::build_column);
    if (key_column != join_columns.key_columns.end()) {
      build_output.key_columns.push_back(
          KeyOutputColumn{.probe_column = key_column->probe_column, .output_column = output_column});
    } else {
      build_output.value_columns.push_back(ValueColumn{.input_column = input_column, .output_column = output_column});
    }
    ++output_column;
  }
  const bool fits_into_tuple =
      build_output.value_columns.size() <= kLargestValueCount &&
      std::ranges::all_of(build_output.value_columns, [&build_types](const ValueColumn& column) {
        return fits_into_payload(build_types[column.input_column].InternalType());
      });
  if (!fits_into_tuple) {
    if (is_numbering_worth_it && try_split_beside_row_number(build_output, build_types, build_statistics)) {
      return build_output;
    }
    for (const ValueColumn& column : build_output.value_columns) {
      store_in_row(build_output, column, build_types);
    }
    build_output.value_columns.clear();
  }
  // A single value is in the tuple as it is; packing saves space only from two values on.
  if (build_output.value_columns.size() >= 2) {
    build_output.packed_layout = choose_packed_layout(build_output.value_columns, build_statistics.ranges);
  }
  return build_output;
}

}  // namespace

//______________________________________________________________________________________________________________________
template <typename Tuple>
PhysicalUnchainedJoin<Tuple>::PhysicalUnchainedJoin(duckdb::PhysicalPlan& physical_plan,
                                                    duckdb::LogicalOperator& logical_join, duckdb::JoinType join_type,
                                                    JoinSides sides, JoinColumns join_columns, BuildOutput build_output,
                                                    duckdb::vector<duckdb::JoinCondition> conditions,
                                                    duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters)
    : PhysicalComparisonJoin{physical_plan,         logical_join, duckdb::PhysicalOperatorType::EXTENSION,
                             std::move(conditions), join_type,    logical_join.estimated_cardinality},
      join_columns_{std::move(join_columns)},
      build_output_{std::move(build_output)} {
  assert((build_output_.packed_layout.has_value()
              ? std::same_as<Tuple, NarrowTuple> &&
                    build_output_.packed_layout->get_columns().size() == build_output_.value_columns.size()
              : build_output_.value_columns.size() <= kValueCount<Tuple>) &&
         "The values must fit into the build tuple.");
  assert((!build_output_.row_number_place.has_value() ||
          (build_output_.packed_layout.has_value() && !build_output_.row_types.empty())) &&
         "A row number stands beside packed values and names a stored row.");
  this->filter_pushdown = std::move(scan_filters);
  this->children.push_back(sides.probe_side);
  this->children.push_back(sides.build_side);
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::InsertionOrderPreservingMap<duckdb::string> PhysicalUnchainedJoin<Tuple>::ParamsToString() const {
  duckdb::InsertionOrderPreservingMap<duckdb::string> parameters = PhysicalComparisonJoin::ParamsToString();
  if (build_output_.row_number_place.has_value()) {
    parameters["Beside Row Number"] = std::to_string(build_output_.row_number_place->get_value_bit_count()) + " bits";
  }
  return parameters;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::unique_ptr<duckdb::GlobalSinkState> PhysicalUnchainedJoin<Tuple>::GetGlobalSinkState(
    duckdb::ClientContext& context) const {
  auto build_side = duckdb::make_uniq<BuildSideState<Tuple>>(context, build_output_.row_types);
  if (this->filter_pushdown != nullptr) {
    build_side->filter_state = this->filter_pushdown->GetGlobalState(context, *this);
  }
  const std::optional<RowNumberPlace>& number_place = build_output_.row_number_place;
  if (number_place.has_value() && build_side->rows.has_value()) {
    build_side->numbered_rows.emplace(build_side->rows->GetLayout().GetRowWidth(), *number_place);
  }
  return build_side;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::unique_ptr<duckdb::LocalSinkState> PhysicalUnchainedJoin<Tuple>::GetLocalSinkState(
    duckdb::ExecutionContext& context) const {
  auto part = duckdb::make_uniq<BuildPartState<Tuple>>(context.client, build_output_.row_types);
  if (this->filter_pushdown != nullptr) {
    part->filter_state =
        this->filter_pushdown->GetLocalState(*this->sink_state->template Cast<BuildSideState<Tuple>>().filter_state);
    duckdb::vector<duckdb::LogicalType> key_types{};
    std::ranges::transform(this->conditions, std::back_inserter(key_types),
                           [](const duckdb::JoinCondition& condition) { return condition.GetRHS().GetReturnType(); });
    part->key_chunk.InitializeEmpty(key_types);
  }
  return part;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::SinkResultType PhysicalUnchainedJoin<Tuple>::Sink(duckdb::ExecutionContext& /*context*/,
                                                          duckdb::DataChunk& chunk,
                                                          duckdb::OperatorSinkInput& input) const {
  auto& part = input.local_state.Cast<BuildPartState<Tuple>>();
  // Optimization E090: the keys and tuples of a chunk are written into lists that are long enough, so the loops need no
  // check of the capacity per row. Evidence: research/experiments/090-sink-loops/.
  assert(chunk.size() <= part.chunk_keys.size() && "Sink() got a chunk with more rows than STANDARD_VECTOR_SIZE.");
  const std::span<JoinKey> key_list{part.chunk_keys};
  std::size_t key_count = 0;
  visit_join_keys(chunk, join_columns_.key_columns, &KeyColumn::build_column, part.packed_keys,
                  [&part, &key_count, key_list](std::size_t row_index, JoinKey key) {
                    part.chunk_rows.set_index(key_count, row_index);
                    key_list[key_count] = key;
                    ++key_count;
                  });
  if (key_count == 0) {
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }
  const std::span<const JoinKey> chunk_keys = key_list.first(key_count);

  if (part.filter_state != nullptr) {
    // The filters expect key column `c` in column `c`. They ignore NULL.
    duckdb::vector<duckdb::idx_t> build_key_columns{};
    std::ranges::transform(join_columns_.key_columns, std::back_inserter(build_key_columns), &KeyColumn::build_column);
    part.key_chunk.ReferenceColumns(chunk, build_key_columns);
    this->filter_pushdown->Sink(part.key_chunk, *part.filter_state);
  }
  extend_key_range(part.key_range, KeyRange{chunk_keys});
  const auto [new_tuples, block_index, first_tuple] = part.tuple_blocks.append(key_count);
  std::ranges::transform(chunk_keys, new_tuples.begin(), [](JoinKey key) { return Tuple{.key = key}; });
  // Only a `NarrowTuple` can hold a packed word.
  const bool is_packed = std::same_as<Tuple, NarrowTuple> && build_output_.packed_layout.has_value();
  if constexpr (std::same_as<Tuple, NarrowTuple>) {
    if (is_packed) {
      for (auto&& [value_column, place, column_nulls] : std::views::zip(
               build_output_.value_columns, build_output_.packed_layout->get_columns(), part.packed_nulls)) {
        // The ranges come from DuckDB's statistics. A value outside of them would change the other values of the word.
        const std::expected<NullPresence, ValueOutOfRange> chunk_nulls =
            write_packed_values(chunk.data[value_column.input_column], part.chunk_rows, place, new_tuples);
        if (!chunk_nulls.has_value()) {
          throw duckdb::InvalidInputException(
              "unchained join: a value of the build side is outside of the range of its column statistics");
        }
        column_nulls = std::max(column_nulls, *chunk_nulls);
      }
    }
  }
  if (!is_packed) {
    std::size_t value_index = 0;
    for (const ValueColumn& value_column : build_output_.value_columns) {
      const std::vector<std::size_t> null_indices =
          write_tuple_values(chunk.data[value_column.input_column], part.chunk_rows, value_index, new_tuples);
      std::ranges::transform(
          null_indices, std::back_inserter(part.null_positions[value_index]), [&](std::size_t null_index) {
            return TuplePosition{.block_index = block_index, .tuple_index = first_tuple + null_index};
          });
      ++value_index;
    }
  }
  if (!part.stored_rows.has_value()) {
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }
  const std::span<const duckdb::data_ptr_t> row_addresses =
      part.stored_rows->append(chunk, build_output_.row_input_columns, part.chunk_rows, key_count);
  refer_to_rows(new_tuples, row_addresses, input.global_state.Cast<BuildSideState<Tuple>>().numbered_rows,
                part.row_numbers);
  return duckdb::SinkResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::SinkCombineResultType PhysicalUnchainedJoin<Tuple>::Combine(duckdb::ExecutionContext& /*context*/,
                                                                    duckdb::OperatorSinkCombineInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState<Tuple>>();
  auto& part = input.local_state.Cast<BuildPartState<Tuple>>();
  // The pins move into the collection, so that the rows stay in memory when the part is destroyed.
  if (part.stored_rows.has_value()) {
    part.stored_rows->rows.FinalizePinState(part.stored_rows->append_state.pin_state);
  }
  const std::scoped_lock lock{build_side.mutex};
  if (part.filter_state != nullptr) {
    this->filter_pushdown->Combine(*build_side.filter_state, *part.filter_state);
  }
  assert(part.stored_rows.has_value() == build_side.rows.has_value() && "Both states must store rows, or none.");
  if (part.stored_rows.has_value() && build_side.rows.has_value()) {
    build_side.rows->Combine(part.stored_rows->rows);
  }
  if (part.key_range.has_value()) {
    extend_key_range(build_side.key_range, *part.key_range);
  }
  // The blocks of this thread go behind the ones of the threads that finished earlier.
  for (const auto& [part_positions, all_positions] : std::views::zip(part.null_positions, build_side.null_positions)) {
    std::ranges::transform(part_positions, std::back_inserter(all_positions),
                           [first_block = build_side.tuple_blocks.get_block_count()](TuplePosition position) {
                             position.block_index += first_block;
                             return position;
                           });
  }
  std::ranges::transform(
      part.packed_nulls, build_side.packed_nulls, build_side.packed_nulls.begin(),
      [](NullPresence part_nulls, NullPresence all_nulls) { return std::max(part_nulls, all_nulls); });
  build_side.tuple_blocks.take_blocks_of(part.tuple_blocks);
  return duckdb::SinkCombineResultType::FINISHED;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::SinkFinalizeType PhysicalUnchainedJoin<Tuple>::Finalize(duckdb::Pipeline& /*pipeline*/,
                                                                duckdb::Event& /*event*/,
                                                                duckdb::ClientContext& context,
                                                                duckdb::OperatorSinkFinalizeInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState<Tuple>>();
  const std::size_t row_count = build_side.tuple_blocks.count_tuples();
  // The ranges refer to the blocks, which stay where they are until the workers free them below.
  const std::vector<std::span<const Tuple>> tuple_ranges = build_side.tuple_blocks.get_ranges();
  assert((!build_side.rows.has_value() || build_side.rows->Count() == row_count) &&
         "Every build tuple needs exactly one row.");
  WorkerTeam team = make_build_team(context, row_count);
  if (build_side.filter_state != nullptr && row_count > 0) {
    std::vector<KeyPart> key_parts{};
    std::ranges::transform(join_columns_.key_columns, std::back_inserter(key_parts),
                           [](const KeyColumn& key_column) { return key_column.part; });
    build_side.key_bitmaps = push_scan_filters(
        context, *this, *build_side.filter_state,
        BuildKeys<Tuple>{.tuple_ranges = tuple_ranges, .tuple_count = row_count, .key_parts = key_parts}, team);
  }
  std::size_t value_index = 0;
  for (const auto& [positions, marker] : std::views::zip(build_side.null_positions, build_side.null_markers)) {
    if (!positions.empty()) {
      const std::vector<std::span<Tuple>> blocks = build_side.tuple_blocks.get_blocks();
      marker = mark_nulls(std::span{blocks}, std::span<const TuplePosition>{positions}, value_index, team);
    }
    ++value_index;
  }
  build_table(std::span{tuple_ranges}, row_count, build_side.key_range,
              this->join_type == duckdb::JoinType::SEMI ? DuplicateKeys::kKeepOne : DuplicateKeys::kRefuse, team,
              build_side.table);
  // The workers free the blocks, because this takes several milliseconds for a large build side.
  team.run_jobs(build_side.tuple_blocks.get_block_count(),
                [&build_side](std::size_t /*worker_index*/, std::size_t block_index) {
                  build_side.tuple_blocks.release_block(block_index);
                });
  build_side.tuple_blocks = TupleBlocks<Tuple>{};
  return row_count == 0 ? duckdb::SinkFinalizeType::NO_OUTPUT_POSSIBLE : duckdb::SinkFinalizeType::READY;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::unique_ptr<duckdb::OperatorState> PhysicalUnchainedJoin<Tuple>::GetOperatorState(
    duckdb::ExecutionContext& /*context*/) const {
  return duckdb::make_uniq<ProbeState<Tuple>>();
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::OperatorResultType PhysicalUnchainedJoin<Tuple>::ExecuteInternal(duckdb::ExecutionContext& /*context*/,
                                                                         duckdb::DataChunk& input,
                                                                         duckdb::DataChunk& chunk,
                                                                         duckdb::GlobalOperatorState& /*global_state*/,
                                                                         duckdb::OperatorState& operator_state) const {
  auto& state = operator_state.Cast<ProbeState<Tuple>>();
  auto& build_side = this->sink_state->template Cast<BuildSideState<Tuple>>();
  assert(!std::holds_alternative<std::monostate>(build_side.table) &&
         "DuckDB must finish the build side before it probes.");
  if (!state.has_probed_chunk) {
    probe_chunk(build_side.table, input, join_columns_.key_columns, this->join_type, state);
    state.has_probed_chunk = true;
  }

  // One input chunk can have more matches than fit into one output chunk, so this function is called again for the
  // rest.
  const std::size_t first_match = state.returned_match_count;
  const std::size_t match_count =
      std::min(state.match_count - first_match, static_cast<std::size_t>(STANDARD_VECTOR_SIZE));
  if (match_count > 0) {
    // The output refers to this part of the list until the next chunk is probed.
    const duckdb::SelectionVector probe_rows{&state.matched_rows[first_match], match_count};
    // Unique matches have ascending rows, so as many matches as rows mean that match `m` belongs to row `m`.
    const bool matches_every_row_once =
        has_unique_matches(build_side.table, this->join_type) && match_count == input.size();
    const auto write_probe_column = [&](duckdb::idx_t input_column, duckdb::idx_t output_column) {
      if (matches_every_row_once) {
        chunk.data[output_column].Reference(input.data[input_column]);
      } else {
        chunk.data[output_column].Slice(input.data[input_column], probe_rows, match_count);
      }
    };
    duckdb::idx_t probe_output_column = 0;
    for (const duckdb::idx_t input_column : join_columns_.probe_output_columns) {
      write_probe_column(input_column, probe_output_column);
      ++probe_output_column;
    }
    // The keys of a match are equal and have the same type.
    for (const KeyOutputColumn& key_column : build_output_.key_columns) {
      write_probe_column(key_column.probe_column, key_column.output_column);
    }
    if (build_output_.packed_layout.has_value()) {
      const std::span<const std::uint64_t> words =
          std::span{state.matched_values.front()}.subspan(first_match, match_count);
      for (const auto& [value_column, place, column_nulls] : std::views::zip(
               build_output_.value_columns, build_output_.packed_layout->get_columns(), build_side.packed_nulls)) {
        read_packed_values(words, place, column_nulls, chunk.data[value_column.output_column]);
      }
    } else {
      for (const auto& [value_column, value_list, null_marker] :
           std::views::zip(build_output_.value_columns, state.matched_values, build_side.null_markers)) {
        write_values(std::span{value_list}.subspan(first_match, match_count), null_marker,
                     chunk.data[value_column.output_column]);
      }
    }
    if (build_side.rows.has_value()) {
      const std::span<const std::uint64_t> addresses =
          find_row_addresses(std::span{state.matched_values.front()}.subspan(first_match, match_count),
                             build_side.numbered_rows, state.numbered_addresses);
      gather_rows(*build_side.rows, addresses, build_output_.row_output_columns, state.row_addresses, chunk);
    }
    chunk.SetChildCardinality(match_count);
    state.returned_match_count += match_count;
  }
  if (state.returned_match_count < state.match_count) {
    return duckdb::OperatorResultType::HAVE_MORE_OUTPUT;
  }
  state.has_probed_chunk = false;
  return duckdb::OperatorResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
duckdb::PhysicalOperator& plan_unchained_join(duckdb::PhysicalPlanGenerator& planner,
                                              duckdb::LogicalOperator& logical_join, duckdb::JoinType join_type,
                                              JoinSides sides, JoinColumns join_columns,
                                              duckdb::vector<duckdb::JoinCondition> conditions,
                                              duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters,
                                              const BuildStatistics& build_statistics) {
  const bool is_numbering_worth_it = sides.build_side.get().estimated_cardinality >= kSmallestNumberedBuild;
  BuildOutput build_output =
      split_build_output(join_columns, sides.build_side.get().GetTypes(), build_statistics, is_numbering_worth_it);
  if (build_output.value_columns.size() <= kValueCount<NarrowTuple> || build_output.packed_layout.has_value()) {
    return planner.Make<PhysicalUnchainedJoin<NarrowTuple>>(logical_join, join_type, sides, std::move(join_columns),
                                                            std::move(build_output), std::move(conditions),
                                                            std::move(scan_filters));
  }
  return planner.Make<PhysicalUnchainedJoin<WideTuple>>(logical_join, join_type, sides, std::move(join_columns),
                                                        std::move(build_output), std::move(conditions),
                                                        std::move(scan_filters));
}

}  // namespace dse
