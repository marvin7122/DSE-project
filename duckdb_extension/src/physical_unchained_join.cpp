#include "physical_unchained_join.h"

#include <algorithm>   // std::clamp, std::min, std::ranges::move, std::ranges::transform
#include <array>       // std::array
#include <bit>         // std::bit_cast
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint64_t, std::uintptr_t
#include <functional>  // std::plus
#include <iterator>    // std::back_inserter
#include <mutex>       // std::mutex, std::scoped_lock
#include <numeric>     // std::transform_reduce
#include <optional>    // std::optional
#include <ranges>      // std::views::iota, std::views::zip
#include <span>        // std::span
#include <utility>     // std::move
#include <variant>     // std::get, std::holds_alternative, std::monostate, std::variant
#include <vector>      // std::vector

#include "bucket_table.h"                                     // dse::BasicBucketTable
#include "dense_key_table.h"                                  // dse::BasicDenseKeyTable, dse::KeyRange
#include "duckdb/common/enums/memory_tag.hpp"                 // duckdb::MemoryTag
#include "duckdb/common/types/row/tuple_data_collection.hpp"  // duckdb::TupleDataCollection
#include "duckdb/execution/physical_plan_generator.hpp"       // duckdb::PhysicalPlanGenerator
#include "duckdb/parallel/task_scheduler.hpp"                 // duckdb::TaskScheduler
#include "join_tuple.h"                                       // dse::ProbeTuple, dse::collect_values
#include "key_types.h"               // dse::NarrowTuple, dse::WideTuple, dse::call_with_key_type
#include "partition_count.h"         // dse::PartitionCount
#include "partitioned_build_side.h"  // dse::BasicPartitionedBuildSide
#include "scan_filters.h"            // dse::push_scan_filters
#include "tuple_values.h"            // dse::TuplePosition, dse::mark_nulls, dse::write_tuple_values, dse::write_values
#include "unchained_hash_table.h"    // dse::BasicUnchainedHashTable
#include "worker_team.h"             // dse::WorkerTeam

namespace dse {

namespace {

// The most values of build columns that a build tuple can hold.
constexpr std::size_t kLargestValueCount = 3;

// The table of a join: none before `Finalize`, a table without hashing for keys from a small range, a table with one
// memory access per probe for other unique keys, or else the unchained table. Evidence: research/experiments/067-* and
// 072-*.
template <typename Tuple>
using JoinTable =
    std::variant<std::monostate, BasicDenseKeyTable<Tuple>, BasicBucketTable<Tuple>, BasicUnchainedHashTable<Tuple>>;

// The number of values that a build tuple of the type `Tuple` holds.
template <typename Tuple>
constexpr std::size_t kValueCount = BasicDenseKeyTable<Tuple>::kValueCount;
static_assert(kValueCount<NarrowTuple> == 1 && kValueCount<WideTuple> == kLargestValueCount,
              "The larger tuple must have a place for every value.");

// The capacity of a block of build tuples: at least the rows of one chunk, and small enough that many workers share the
// blocks evenly.
constexpr std::size_t kTuplesPerBlock = 4096;
static_assert(kTuplesPerBlock >= STANDARD_VECTOR_SIZE, "The tuples of one chunk must fit into one block.");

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
// Return the row layout for columns of the types `column_types`.
// Requires: there is at least one column, because DuckDB divides by the size of a row.
duckdb::shared_ptr<duckdb::TupleDataLayout> make_row_layout(const duckdb::vector<duckdb::LogicalType>& column_types) {
  assert(!column_types.empty() && "A row layout needs a column; a join without row columns must not store rows.");
  auto layout = duckdb::make_shared_ptr<duckdb::TupleDataLayout>();
  layout->Initialize(column_types, duckdb::TupleDataValidityType::CAN_HAVE_NULL_VALUES);
  return layout;
}

// Represents the build side after all threads have finished, and before that the parts of the finished threads.
template <typename Tuple>
struct BuildSideState : public duckdb::GlobalSinkState {
  std::mutex mutex{};  // Protects the other members until `Finalize`.
  std::optional<duckdb::TupleDataCollection>
      rows{};                                      // The pinned rows of the build side; empty if they have no column.
  std::vector<std::vector<Tuple>> tuple_blocks{};  // The build tuples of all finished threads.
  std::optional<KeyRange> key_range{};             // The range of the keys of all tuples; empty if there is none.
  // `null_positions[v]` = the tuples whose value `v` is NULL.
  std::array<std::vector<TuplePosition>, kValueCount<Tuple>> null_positions{};
  // `null_markers[v]` = the number that stands for NULL in value `v`, if a tuple has NULL there.
  std::array<std::optional<Payload>, kValueCount<Tuple>> null_markers{};
  duckdb::unique_ptr<duckdb::JoinFilterGlobalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::unique_ptr<duckdb::PrefixRangeFilter> key_bitmap{};        // The bitmap that the scans refer to; can be null.
  JoinTable<Tuple> table{};                                          // The table; `Finalize` builds it.

  //______________________________________________________________________________________
  // Construct an empty build side for rows with columns of the types `row_types`, or without rows if there is none.
  BuildSideState(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& row_types) {
    if (!row_types.empty()) {
      rows.emplace(context, make_row_layout(row_types), duckdb::MemoryTag::HASH_TABLE);
    }
  }
};

// Represents the rows that one thread has stored.
struct RowsOfThread {
  duckdb::TupleDataCollection rows;             // The rows of this thread.
  duckdb::TupleDataAppendState append_state{};  // The place in `rows` where the next rows go.
  duckdb::DataChunk row_columns{};              // The columns of the current chunk that the rows store.

  //______________________________________________________________________________________
  // Construct an empty collection of rows with columns of the types `row_types`.
  RowsOfThread(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& row_types)
      : rows{context, make_row_layout(row_types), duckdb::MemoryTag::HASH_TABLE} {
    // The rows stay pinned, so that their addresses remain valid until the query ends.
    rows.InitializeAppend(append_state, duckdb::TupleDataPinProperties::KEEP_EVERYTHING_PINNED);
    row_columns.InitializeEmpty(row_types);
  }
};

// Represents the part of the build side that one thread has read.
template <typename Tuple>
struct BuildPartState : public duckdb::LocalSinkState {
  std::optional<RowsOfThread> stored_rows{};       // The rows; empty if they have no column.
  std::vector<std::vector<Tuple>> tuple_blocks{};  // One tuple per row; only the last block has free places.
  std::optional<KeyRange> key_range{};             // The range of the keys of all tuples; empty if there is none.
  // `null_positions[v]` = the tuples whose value `v` is NULL.
  std::array<std::vector<TuplePosition>, kValueCount<Tuple>> null_positions{};
  std::vector<JoinKey> chunk_keys{};                                // The keys of the current chunk that are not NULL.
  duckdb::SelectionVector chunk_rows{STANDARD_VECTOR_SIZE};         // `chunk_rows[i]` = the row of `chunk_keys[i]`.
  duckdb::unique_ptr<duckdb::JoinFilterLocalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::DataChunk key_chunk{};                                    // The key column of the current chunk.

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
  std::vector<duckdb::sel_t> matched_rows{};  // `matched_rows[m]` = the probe row of match `m`.
  // `matched_values[v][m]` = value `v` of the build tuple of match `m`.
  std::array<std::vector<std::uint64_t>, kValueCount<Tuple>> matched_values{};
  std::size_t match_count{0};                                  // The number of matches; the lists can be longer.
  std::size_t returned_match_count{0};                         // The number of matches that were already returned.
  bool has_probed_chunk{false};                                // Whether the matches belong to the current chunk.
  duckdb::Vector row_addresses{duckdb::LogicalType::POINTER};  // The addresses for one output chunk.
};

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
// Return the partition count for the build of `tuple_count` tuples of the type `Tuple` by `team`.
//
// More partitions make each one fit into a smaller cache, but every worker fills its own memory for every partition,
// which takes longer than the build itself if the partitions are small. Evidence: research/experiments/063-*.
template <typename Tuple>
PartitionCount choose_partition_count(std::size_t tuple_count, const WorkerTeam& team) {
  if (team.get_worker_count() == 1) {
    // One worker fills few partitions at a time, so that each can fit into the L2 cache. Evidence: experiments/009-*.
    constexpr std::size_t kLargestPartitionBytes = std::size_t{1} << 17U;
    return PartitionCount::round_up((tuple_count * sizeof(Tuple)) / kLargestPartitionBytes);
  }
  constexpr std::size_t kTuplesPerPartition = 65'536;
  constexpr std::size_t kLeastPartitionCount = 16;
  constexpr std::size_t kLargestPartitionCount = 1024;
  return PartitionCount::round_up(
      std::clamp(tuple_count / kTuplesPerPartition, kLeastPartitionCount, kLargestPartitionCount));
}

//______________________________________________________________________________________
// Let `table` hold the tuples of all `tuple_blocks`, which hold `tuple_count` tuples together with keys in
// `key_range`, built by `team`. There is no `key_range` if there is no tuple.
template <typename Tuple>
void build_table(const std::vector<std::vector<Tuple>>& tuple_blocks, std::size_t tuple_count,
                 const std::optional<KeyRange>& key_range, WorkerTeam& team, JoinTable<Tuple>& table) {
  if (key_range.has_value() && BasicDenseKeyTable<Tuple>::is_suited_for(*key_range, tuple_count)) {
    table.template emplace<BasicDenseKeyTable<Tuple>>(tuple_blocks, tuple_count, *key_range, team);
  } else {
    const PartitionCount partition_count = choose_partition_count<Tuple>(tuple_count, team);
    const BasicPartitionedBuildSide<Tuple> build_side{tuple_blocks, partition_count, team};
    assert(build_side.count_tuples() == tuple_count && "Every build row needs exactly one build tuple.");
    if (const std::optional<JoinKey> absent_key = key_range.and_then(&KeyRange::find_absent_key);
        absent_key.has_value()) {
      if (auto bucket_table = BasicBucketTable<Tuple>::try_build(build_side, *absent_key, team);
          bucket_table.has_value()) {
        table.template emplace<BasicBucketTable<Tuple>>(*std::move(bucket_table));
        return;
      }
    }
    table.template emplace<BasicUnchainedHashTable<Tuple>>(build_side, team);
  }
}

//______________________________________________________________________________________
// Return whether `table` finds at most one match per probe row, in the order of the rows.
template <typename Tuple>
bool has_unique_matches(const JoinTable<Tuple>& table) {
  return std::holds_alternative<BasicBucketTable<Tuple>>(table) ||
         (std::holds_alternative<BasicDenseKeyTable<Tuple>>(table) &&
          std::get<BasicDenseKeyTable<Tuple>>(table).has_unique_keys());
}

//______________________________________________________________________________________
// Replace the matches in `state` by all matches of the keys of `input` in `table`, a table with unique keys.
template <typename Tuple, typename Table>
void find_unique_matches(const Table& table, duckdb::DataChunk& input, duckdb::idx_t key_column_index,
                         ProbeState<Tuple>& state) {
  duckdb::UnifiedVectorFormat key_column{};
  input.data[key_column_index].ToUnifiedFormat(key_column);

  state.matched_rows.resize(STANDARD_VECTOR_SIZE);
  std::array<std::span<std::uint64_t>, kValueCount<Tuple>> matched_values{};
  for (auto [value_list, value_span] : std::views::zip(state.matched_values, matched_values)) {
    value_list.resize(STANDARD_VECTOR_SIZE);
    value_span = value_list;
  }
  state.returned_match_count = 0;
  call_with_key_type(input.data[key_column_index].GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(key_column);
    const auto read_key = [values](std::size_t value_index) {
      return JoinKey{
          static_cast<std::uint64_t>(values[value_index])};  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    };
    const auto find_matches = [&](auto get_key) {
      state.match_count = table.find_unique_matches(input.size(), get_key, state.matched_rows, matched_values);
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

//______________________________________________________________________________________
// Replace the matches in `state` by all matches of the keys of `input` in `table`. Requires: `table` is built.
template <typename Tuple>
void probe_chunk(const JoinTable<Tuple>& table, duckdb::DataChunk& input, duckdb::idx_t key_column_index,
                 ProbeState<Tuple>& state) {
  if (has_unique_matches(table)) {
    if (std::holds_alternative<BasicBucketTable<Tuple>>(table)) {
      find_unique_matches(std::get<BasicBucketTable<Tuple>>(table), input, key_column_index, state);
    } else {
      find_unique_matches(std::get<BasicDenseKeyTable<Tuple>>(table), input, key_column_index, state);
    }
    return;
  }
  state.probe_tuples.clear();
  state.matched_rows.clear();
  std::ranges::for_each(state.matched_values, [](auto& value_list) { value_list.clear(); });
  state.returned_match_count = 0;
  visit_keys(input, key_column_index, [&state](std::size_t row_index, JoinKey key) {
    state.probe_tuples.push_back(ProbeTuple{.key = key, .payload = Payload{row_index}});
  });
  using Values = BasicDenseKeyTable<Tuple>::Values;
  const auto append_match = [&state](const ProbeTuple& probe_tuple, const Values& build_values) {
    state.matched_rows.push_back(static_cast<duckdb::sel_t>(probe_tuple.payload.bits));
    for (const auto& [value_list, value] : std::views::zip(state.matched_values, build_values)) {
      value_list.push_back(value);
    }
  };
  if (std::holds_alternative<BasicDenseKeyTable<Tuple>>(table)) {
    std::get<BasicDenseKeyTable<Tuple>>(table).for_each_match_batched(state.probe_tuples, append_match);
  } else {
    std::get<BasicUnchainedHashTable<Tuple>>(table).for_each_tuple_match_batched(
        state.probe_tuples, [&append_match](const ProbeTuple& probe_tuple, const Tuple& build_tuple) {
          append_match(probe_tuple, collect_values(build_tuple));
        });
  }
  state.match_count = state.matched_rows.size();
}

//______________________________________________________________________________________
// Return where the build columns of a join with `join_columns` come from; `build_types` are the types of all columns of
// the build side.
BuildOutput split_build_output(const JoinColumns& join_columns,
                               const duckdb::vector<duckdb::LogicalType>& build_types) {
  BuildOutput build_output{};
  duckdb::idx_t output_column = join_columns.probe_output_columns.size();
  for (const duckdb::idx_t input_column : join_columns.build_output_columns) {
    if (input_column == join_columns.build_key_column) {
      build_output.key_output_columns.push_back(output_column);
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
    for (const ValueColumn& column : build_output.value_columns) {
      build_output.row_input_columns.push_back(column.input_column);
      build_output.row_output_columns.push_back(column.output_column);
      build_output.row_types.push_back(build_types[column.input_column]);
    }
    build_output.value_columns.clear();
  }
  return build_output;
}

}  // namespace

//______________________________________________________________________________________________________________________
template <typename Tuple>
PhysicalUnchainedJoin<Tuple>::PhysicalUnchainedJoin(duckdb::PhysicalPlan& physical_plan,
                                                    duckdb::LogicalOperator& logical_join, JoinSides sides,
                                                    JoinColumns join_columns, BuildOutput build_output,
                                                    duckdb::vector<duckdb::JoinCondition> conditions,
                                                    duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters)
    : PhysicalComparisonJoin{physical_plan,
                             logical_join,
                             duckdb::PhysicalOperatorType::EXTENSION,
                             std::move(conditions),
                             duckdb::JoinType::INNER,
                             logical_join.estimated_cardinality},
      join_columns_{std::move(join_columns)},
      build_output_{std::move(build_output)} {
  assert(build_output_.value_columns.size() <= kValueCount<Tuple> && "The values must fit into the build tuple.");
  this->filter_pushdown = std::move(scan_filters);
  this->children.push_back(sides.probe_side);
  this->children.push_back(sides.build_side);
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::unique_ptr<duckdb::GlobalSinkState> PhysicalUnchainedJoin<Tuple>::GetGlobalSinkState(
    duckdb::ClientContext& context) const {
  auto build_side = duckdb::make_uniq<BuildSideState<Tuple>>(context, build_output_.row_types);
  if (this->filter_pushdown != nullptr) {
    build_side->filter_state = this->filter_pushdown->GetGlobalState(context, *this);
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
    part->key_chunk.InitializeEmpty({this->conditions[0].GetRHS().GetReturnType()});
  }
  return part;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::SinkResultType PhysicalUnchainedJoin<Tuple>::Sink(duckdb::ExecutionContext& /*context*/,
                                                          duckdb::DataChunk& chunk,
                                                          duckdb::OperatorSinkInput& input) const {
  auto& part = input.local_state.Cast<BuildPartState<Tuple>>();
  part.chunk_keys.clear();
  visit_keys(chunk, join_columns_.build_key_column, [&part](std::size_t row_index, JoinKey key) {
    part.chunk_rows.set_index(part.chunk_keys.size(), row_index);
    part.chunk_keys.push_back(key);
  });
  if (part.chunk_keys.empty()) {
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }

  if (part.filter_state != nullptr) {
    // The filters expect the keys in the first column. They ignore NULL.
    part.key_chunk.ReferenceColumns(chunk, {join_columns_.build_key_column});
    this->filter_pushdown->Sink(part.key_chunk, *part.filter_state);
  }
  if (part.tuple_blocks.empty() || part.tuple_blocks.back().size() + part.chunk_keys.size() > kTuplesPerBlock) {
    part.tuple_blocks.emplace_back().reserve(kTuplesPerBlock);
  }
  extend_key_range(part.key_range, KeyRange{part.chunk_keys});
  std::vector<Tuple>& tuple_block = part.tuple_blocks.back();
  const std::size_t first_tuple = tuple_block.size();
  std::ranges::transform(part.chunk_keys, std::back_inserter(tuple_block),
                         [](JoinKey key) { return Tuple{.key = key}; });
  const std::span<Tuple> new_tuples = std::span{tuple_block}.subspan(first_tuple);
  std::size_t value_index = 0;
  for (const ValueColumn& value_column : build_output_.value_columns) {
    const std::vector<std::size_t> null_indices =
        write_tuple_values(chunk.data[value_column.input_column], part.chunk_rows, value_index, new_tuples);
    std::ranges::transform(
        null_indices, std::back_inserter(part.null_positions[value_index]), [&](std::size_t null_index) {
          return TuplePosition{.block_index = part.tuple_blocks.size() - 1, .tuple_index = first_tuple + null_index};
        });
    ++value_index;
  }
  if (!part.stored_rows.has_value()) {
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }
  RowsOfThread& stored_rows = *part.stored_rows;
  stored_rows.row_columns.ReferenceColumns(chunk, build_output_.row_input_columns);
  stored_rows.rows.Append(stored_rows.append_state, stored_rows.row_columns, part.chunk_rows, part.chunk_keys.size());
  // `Append` leaves the address of every new row in the append state.
  const std::span<const duckdb::data_ptr_t> row_addresses{
      duckdb::FlatVector::GetData<duckdb::data_ptr_t>(stored_rows.append_state.chunk_state.row_locations),
      part.chunk_keys.size()};
  for (const auto& [tuple, row_address] : std::views::zip(new_tuples, row_addresses)) {
    tuple.payload = Payload{std::bit_cast<std::uintptr_t>(row_address)};
  }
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
                           [first_block = build_side.tuple_blocks.size()](TuplePosition position) {
                             position.block_index += first_block;
                             return position;
                           });
  }
  std::ranges::move(part.tuple_blocks, std::back_inserter(build_side.tuple_blocks));
  return duckdb::SinkCombineResultType::FINISHED;
}

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::SinkFinalizeType PhysicalUnchainedJoin<Tuple>::Finalize(duckdb::Pipeline& /*pipeline*/,
                                                                duckdb::Event& /*event*/,
                                                                duckdb::ClientContext& context,
                                                                duckdb::OperatorSinkFinalizeInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState<Tuple>>();
  const std::size_t row_count =
      std::transform_reduce(build_side.tuple_blocks.begin(), build_side.tuple_blocks.end(), std::size_t{0}, std::plus{},
                            [](const std::vector<Tuple>& tuple_block) { return tuple_block.size(); });
  assert((!build_side.rows.has_value() || build_side.rows->Count() == row_count) &&
         "Every build tuple needs exactly one row.");
  // The threads are the ones of a `WorkerTeam` and not DuckDB's: DuckDB calls `Finalize` on one thread, while its other
  // threads wait for the table or work on independent parts of the query. For a small build side, starting the threads
  // takes longer than the work.
  constexpr std::size_t kLeastParallelTupleCount = 100'000;
  const auto thread_count = static_cast<std::size_t>(duckdb::TaskScheduler::GetScheduler(context).NumberOfThreads());
  WorkerTeam team{row_count < kLeastParallelTupleCount ? 1 : thread_count};
  if (build_side.filter_state != nullptr && row_count > 0) {
    build_side.key_bitmap =
        push_scan_filters(context, *this, *build_side.filter_state,
                          BuildKeys<Tuple>{.tuple_blocks = build_side.tuple_blocks, .tuple_count = row_count}, team);
  }
  std::size_t value_index = 0;
  for (const auto& [positions, marker] : std::views::zip(build_side.null_positions, build_side.null_markers)) {
    if (!positions.empty()) {
      marker = mark_nulls(build_side.tuple_blocks, std::span<const TuplePosition>{positions}, value_index, team);
    }
    ++value_index;
  }
  build_table(build_side.tuple_blocks, row_count, build_side.key_range, team, build_side.table);
  // The workers free the blocks, because this takes several milliseconds for a large build side.
  team.run_jobs(build_side.tuple_blocks.size(), [&build_side](std::size_t /*worker_index*/, std::size_t block_index) {
    build_side.tuple_blocks[block_index] = std::vector<Tuple>{};
  });
  build_side.tuple_blocks.clear();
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
    probe_chunk(build_side.table, input, join_columns_.probe_key_column, state);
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
    const bool matches_every_row_once = has_unique_matches(build_side.table) && match_count == input.size();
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
    for (const duckdb::idx_t output_column : build_output_.key_output_columns) {
      write_probe_column(join_columns_.probe_key_column, output_column);
    }
    for (const auto& [value_column, value_list, null_marker] :
         std::views::zip(build_output_.value_columns, state.matched_values, build_side.null_markers)) {
      write_values(std::span{value_list}.subspan(first_match, match_count), null_marker,
                   chunk.data[value_column.output_column]);
    }
    if (build_side.rows.has_value()) {
      const std::span<duckdb::data_ptr_t> row_addresses{
          duckdb::FlatVector::GetDataMutable<duckdb::data_ptr_t>(state.row_addresses), match_count};
      std::ranges::transform(std::span{state.matched_values.front()}.subspan(first_match, match_count),
                             row_addresses.begin(),
                             [](std::uint64_t payload) { return std::bit_cast<duckdb::data_ptr_t>(payload); });
      const duckdb::SelectionVector& all_rows = *duckdb::FlatVector::IncrementalSelectionVector();
      for (const std::size_t column : std::views::iota(std::size_t{0}, build_output_.row_types.size())) {
        duckdb::Vector& build_column = chunk.data[build_output_.row_output_columns[column]];
        build_side.rows->Gather(state.row_addresses, all_rows, match_count, column, build_column, all_rows, nullptr);
        duckdb::FlatVector::SetSize(build_column, match_count);
      }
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
                                              duckdb::LogicalOperator& logical_join, JoinSides sides,
                                              JoinColumns join_columns,
                                              duckdb::vector<duckdb::JoinCondition> conditions,
                                              duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters) {
  BuildOutput build_output = split_build_output(join_columns, sides.build_side.get().GetTypes());
  if (build_output.value_columns.size() <= kValueCount<NarrowTuple>) {
    return planner.Make<PhysicalUnchainedJoin<NarrowTuple>>(logical_join, sides, std::move(join_columns),
                                                            std::move(build_output), std::move(conditions),
                                                            std::move(scan_filters));
  }
  return planner.Make<PhysicalUnchainedJoin<WideTuple>>(logical_join, sides, std::move(join_columns),
                                                        std::move(build_output), std::move(conditions),
                                                        std::move(scan_filters));
}

}  // namespace dse
