#include "physical_unchained_join.h"

#include <algorithm>   // std::clamp, std::min, std::ranges::move, std::ranges::transform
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
#include <vector>      // std::vector

#include "duckdb/common/enums/memory_tag.hpp"                 // duckdb::MemoryTag
#include "duckdb/common/types/row/tuple_data_collection.hpp"  // duckdb::TupleDataCollection
#include "duckdb/parallel/task_scheduler.hpp"                 // duckdb::TaskScheduler
#include "join_tuple.h"                                       // dse::ProbeTuple, dse::SizedBuildTuple
#include "key_types.h"                                        // dse::RowTuple, dse::call_with_key_type
#include "partition_count.h"                                  // dse::PartitionCount
#include "partitioned_build_side.h"                           // dse::BasicPartitionedBuildSide
#include "scan_filters.h"                                     // dse::push_scan_filters
#include "tuple_values.h"  // dse::NullableValue, dse::TuplePosition, dse::ValuePayload, dse::append_value_tuples
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable
#include "worker_team.h"           // dse::WorkerTeam

namespace dse {

namespace {

using RowTable = BasicUnchainedHashTable<RowTuple>;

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
struct BuildSideState : public duckdb::GlobalSinkState {
  std::mutex mutex{};  // Protects the other members until `Finalize`.
  std::optional<duckdb::TupleDataCollection>
      rows{};  // The pinned rows of the build side; empty if they have no column.
  std::vector<std::vector<RowTuple>> tuple_blocks{};  // The build tuples of all finished threads.
  std::vector<TuplePosition> null_positions{};        // The tuples whose value is NULL, if the payloads are values.
  std::vector<std::vector<NullableValue>> nullable_values{};  // The values if one is NULL; the table refers to them.
  duckdb::unique_ptr<duckdb::JoinFilterGlobalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::unique_ptr<duckdb::PrefixRangeFilter> key_bitmap{};        // The bitmap that the scans refer to; can be null.
  std::optional<RowTable> table{};                                   // The table; has a value after `Finalize`.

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
struct BuildPartState : public duckdb::LocalSinkState {
  std::optional<RowsOfThread> stored_rows{};          // The rows; empty if they have no column.
  std::vector<std::vector<RowTuple>> tuple_blocks{};  // One tuple per row; only the last block has free places.
  std::vector<TuplePosition> null_positions{};        // The tuples whose value is NULL, if the payloads are values.
  std::vector<JoinKey> chunk_keys{};                  // The keys of the current chunk that are not NULL.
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
struct ProbeState : public duckdb::CachingOperatorState {
  std::vector<ProbeTuple> probe_tuples{};     // The keys of the current chunk; the payload is the row in the chunk.
  std::vector<std::uint32_t> matched_rows{};  // `matched_rows[m]` = the probe row of match `m`.
  std::vector<std::uint64_t>
      matched_payloads{};               // `matched_payloads[m]` = the payload of the build tuple of match `m`.
  std::size_t returned_match_count{0};  // The number of matches that were already returned.
  bool has_probed_chunk{false};         // Whether the matches belong to the current chunk.
  duckdb::Vector row_addresses{duckdb::LogicalType::POINTER};  // The addresses for one output chunk.
};

//______________________________________________________________________________________
// Return the partition count for a parallel build of `tuple_count` tuples.
//
// More partitions make each one fit into a smaller cache, but every worker fills its own memory for every partition,
// which takes longer than the build itself if the partitions are small. Evidence: research/experiments/063-*.
PartitionCount choose_partition_count(std::size_t tuple_count) {
  constexpr std::size_t kTuplesPerPartition = 65'536;
  constexpr std::size_t kLeastPartitionCount = 16;
  constexpr std::size_t kLargestPartitionCount = 1024;
  return PartitionCount::round_up(
      std::clamp(tuple_count / kTuplesPerPartition, kLeastPartitionCount, kLargestPartitionCount));
}

//______________________________________________________________________________________
// Return the table over the tuples of all `tuple_blocks`, which hold `tuple_count` tuples together, built by `team`.
RowTable build_table(const std::vector<std::vector<RowTuple>>& tuple_blocks, std::size_t tuple_count,
                     WorkerTeam& team) {
  if (team.get_worker_count() > 1) {
    const BasicPartitionedBuildSide<RowTuple> build_side{tuple_blocks, choose_partition_count(tuple_count), team};
    assert(build_side.count_tuples() == tuple_count && "Every build row needs exactly one build tuple.");
    return RowTable{build_side, team};
  }

  std::vector<RowTuple> build_tuples{};
  build_tuples.reserve(tuple_count);
  for (const std::vector<RowTuple>& tuple_block : tuple_blocks) {
    build_tuples.insert(build_tuples.end(), tuple_block.begin(), tuple_block.end());
  }
  assert(build_tuples.size() == tuple_count && "Every build row needs exactly one build tuple.");
  return RowTable{build_tuples};
}

//______________________________________________________________________________________
// Replace the matches in `state` by all matches of the keys of `input` in `table`.
void probe_chunk(const RowTable& table, duckdb::DataChunk& input, duckdb::idx_t key_column_index, ProbeState& state) {
  state.probe_tuples.clear();
  state.matched_rows.clear();
  state.matched_payloads.clear();
  state.returned_match_count = 0;
  visit_keys(input, key_column_index, [&state](std::size_t row_index, JoinKey key) {
    state.probe_tuples.push_back(ProbeTuple{.key = key, .payload = Payload{row_index}});
  });
  table.for_each_match_batched(state.probe_tuples, [&state](const ProbeTuple& probe_tuple, Payload build_payload) {
    state.matched_rows.push_back(static_cast<std::uint32_t>(probe_tuple.payload.bits));
    state.matched_payloads.push_back(build_payload.bits);
  });
}

}  // namespace

//______________________________________________________________________________________________________________________
PhysicalUnchainedJoin::PhysicalUnchainedJoin(duckdb::PhysicalPlan& physical_plan, duckdb::LogicalOperator& logical_join,
                                             JoinSides sides, JoinColumns join_columns,
                                             duckdb::vector<duckdb::JoinCondition> conditions,
                                             duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters)
    : PhysicalComparisonJoin{physical_plan,
                             logical_join,
                             duckdb::PhysicalOperatorType::EXTENSION,
                             std::move(conditions),
                             duckdb::JoinType::INNER,
                             logical_join.estimated_cardinality},
      join_columns_{std::move(join_columns)} {
  filter_pushdown = std::move(scan_filters);
  children.push_back(sides.probe_side);
  children.push_back(sides.build_side);
  duckdb::idx_t output_column = join_columns_.probe_output_columns.size();
  for (const duckdb::idx_t input_column : join_columns_.build_output_columns) {
    if (input_column == join_columns_.build_key_column) {
      key_output_columns_.push_back(output_column);
    } else {
      row_input_columns_.push_back(input_column);
      row_output_columns_.push_back(output_column);
      row_types_.push_back(sides.build_side.get().GetTypes()[input_column]);
    }
    ++output_column;
  }
  if (row_types_.size() == 1 && fits_into_payload(row_types_[0].InternalType())) {
    value_column_ = ValueColumn{.input_column = row_input_columns_[0], .output_column = row_output_columns_[0]};
    row_input_columns_.clear();
    row_output_columns_.clear();
    row_types_.clear();
  }
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::GlobalSinkState> PhysicalUnchainedJoin::GetGlobalSinkState(
    duckdb::ClientContext& context) const {
  auto build_side = duckdb::make_uniq<BuildSideState>(context, row_types_);
  if (filter_pushdown != nullptr) {
    build_side->filter_state = filter_pushdown->GetGlobalState(context, *this);
  }
  return build_side;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::LocalSinkState> PhysicalUnchainedJoin::GetLocalSinkState(
    duckdb::ExecutionContext& context) const {
  auto part = duckdb::make_uniq<BuildPartState>(context.client, row_types_);
  if (filter_pushdown != nullptr) {
    part->filter_state = filter_pushdown->GetLocalState(*sink_state->Cast<BuildSideState>().filter_state);
    part->key_chunk.InitializeEmpty({conditions[0].GetRHS().GetReturnType()});
  }
  return part;
}

//______________________________________________________________________________________________________________________
duckdb::SinkResultType PhysicalUnchainedJoin::Sink(duckdb::ExecutionContext& /*context*/, duckdb::DataChunk& chunk,
                                                   duckdb::OperatorSinkInput& input) const {
  auto& part = input.local_state.Cast<BuildPartState>();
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
    filter_pushdown->Sink(part.key_chunk, *part.filter_state);
  }
  if (part.tuple_blocks.empty() || part.tuple_blocks.back().size() + part.chunk_keys.size() > kTuplesPerBlock) {
    part.tuple_blocks.emplace_back().reserve(kTuplesPerBlock);
  }
  std::vector<RowTuple>& tuple_block = part.tuple_blocks.back();
  if (value_column_.has_value()) {
    append_value_tuples(chunk.data[value_column_->input_column], part.chunk_rows, part.chunk_keys, part.tuple_blocks,
                        part.null_positions);
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }
  if (!part.stored_rows.has_value()) {
    // The output needs nothing from the build side, so that no payload is read later.
    for (const JoinKey key : part.chunk_keys) {
      tuple_block.push_back(RowTuple{.key = key, .payload = Payload{0}});
    }
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }
  RowsOfThread& stored_rows = *part.stored_rows;
  stored_rows.row_columns.ReferenceColumns(chunk, row_input_columns_);
  stored_rows.rows.Append(stored_rows.append_state, stored_rows.row_columns, part.chunk_rows, part.chunk_keys.size());
  // `Append` leaves the address of every new row in the append state.
  const std::span<const duckdb::data_ptr_t> row_addresses{
      duckdb::FlatVector::GetData<duckdb::data_ptr_t>(stored_rows.append_state.chunk_state.row_locations),
      part.chunk_keys.size()};
  for (const auto [key, row_address] : std::views::zip(part.chunk_keys, row_addresses)) {
    tuple_block.push_back(RowTuple{.key = key, .payload = Payload{std::bit_cast<std::uintptr_t>(row_address)}});
  }
  return duckdb::SinkResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
duckdb::SinkCombineResultType PhysicalUnchainedJoin::Combine(duckdb::ExecutionContext& /*context*/,
                                                             duckdb::OperatorSinkCombineInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState>();
  auto& part = input.local_state.Cast<BuildPartState>();
  // The pins move into the collection, so that the rows stay in memory when the part is destroyed.
  if (part.stored_rows.has_value()) {
    part.stored_rows->rows.FinalizePinState(part.stored_rows->append_state.pin_state);
  }
  const std::scoped_lock lock{build_side.mutex};
  if (part.filter_state != nullptr) {
    filter_pushdown->Combine(*build_side.filter_state, *part.filter_state);
  }
  assert(part.stored_rows.has_value() == build_side.rows.has_value() && "Both states must store rows, or none.");
  if (part.stored_rows.has_value() && build_side.rows.has_value()) {
    build_side.rows->Combine(part.stored_rows->rows);
  }
  // The blocks of this thread go behind the ones of the threads that finished earlier.
  std::ranges::transform(part.null_positions, std::back_inserter(build_side.null_positions),
                         [first_block = build_side.tuple_blocks.size()](TuplePosition position) {
                           position.block_index += first_block;
                           return position;
                         });
  std::ranges::move(part.tuple_blocks, std::back_inserter(build_side.tuple_blocks));
  return duckdb::SinkCombineResultType::FINISHED;
}

//______________________________________________________________________________________________________________________
duckdb::SinkFinalizeType PhysicalUnchainedJoin::Finalize(duckdb::Pipeline& /*pipeline*/, duckdb::Event& /*event*/,
                                                         duckdb::ClientContext& context,
                                                         duckdb::OperatorSinkFinalizeInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState>();
  const std::size_t row_count =
      std::transform_reduce(build_side.tuple_blocks.begin(), build_side.tuple_blocks.end(), std::size_t{0}, std::plus{},
                            [](const std::vector<RowTuple>& tuple_block) { return tuple_block.size(); });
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
                          BuildKeys{.tuple_blocks = build_side.tuple_blocks, .tuple_count = row_count}, team);
  }
  if (!build_side.null_positions.empty()) {
    build_side.nullable_values = move_values_out_of_tuples(build_side.tuple_blocks, build_side.null_positions, team);
  }
  build_side.table.emplace(build_table(build_side.tuple_blocks, row_count, team));
  // The workers free the blocks, because this takes several milliseconds for a large build side.
  team.run_jobs(build_side.tuple_blocks.size(), [&build_side](std::size_t /*worker_index*/, std::size_t block_index) {
    build_side.tuple_blocks[block_index] = std::vector<RowTuple>{};
  });
  build_side.tuple_blocks.clear();
  return row_count == 0 ? duckdb::SinkFinalizeType::NO_OUTPUT_POSSIBLE : duckdb::SinkFinalizeType::READY;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::OperatorState> PhysicalUnchainedJoin::GetOperatorState(
    duckdb::ExecutionContext& /*context*/) const {
  return duckdb::make_uniq<ProbeState>();
}

//______________________________________________________________________________________________________________________
duckdb::OperatorResultType PhysicalUnchainedJoin::ExecuteInternal(duckdb::ExecutionContext& /*context*/,
                                                                  duckdb::DataChunk& input, duckdb::DataChunk& chunk,
                                                                  duckdb::GlobalOperatorState& /*global_state*/,
                                                                  duckdb::OperatorState& operator_state) const {
  auto& state = operator_state.Cast<ProbeState>();
  auto& build_side = sink_state->Cast<BuildSideState>();
  assert(build_side.table.has_value() && "DuckDB must finish the build side before it probes.");
  if (!state.has_probed_chunk) {
    probe_chunk(*build_side.table, input, join_columns_.probe_key_column, state);
    state.has_probed_chunk = true;
  }

  // One input chunk can have more matches than fit into one output chunk, so this function is called again for the
  // rest.
  const std::size_t first_match = state.returned_match_count;
  const std::size_t match_count =
      std::min(state.matched_rows.size() - first_match, static_cast<std::size_t>(STANDARD_VECTOR_SIZE));
  if (match_count > 0) {
    duckdb::SelectionVector probe_rows{match_count};
    const std::span<duckdb::data_ptr_t> row_addresses{
        duckdb::FlatVector::GetDataMutable<duckdb::data_ptr_t>(state.row_addresses), match_count};
    for (const std::size_t output_index : std::views::iota(std::size_t{0}, match_count)) {
      probe_rows.set_index(output_index, state.matched_rows[first_match + output_index]);
      // Without rows, the payloads are no addresses, and nothing reads this vector.
      row_addresses[output_index] =
          std::bit_cast<duckdb::data_ptr_t>(state.matched_payloads[first_match + output_index]);
    }
    const std::size_t probe_column_count = join_columns_.probe_output_columns.size();
    for (const std::size_t column : std::views::iota(std::size_t{0}, probe_column_count)) {
      chunk.data[column].Slice(input.data[join_columns_.probe_output_columns[column]], probe_rows, match_count);
    }
    const duckdb::SelectionVector& all_rows = *duckdb::FlatVector::IncrementalSelectionVector();
    // The keys of a match are equal and have the same type.
    for (const duckdb::idx_t output_column : key_output_columns_) {
      chunk.data[output_column].Slice(input.data[join_columns_.probe_key_column], probe_rows, match_count);
    }
    if (value_column_.has_value()) {
      write_values(std::span{state.matched_payloads}.subspan(first_match, match_count),
                   build_side.nullable_values.empty() ? ValuePayload::kValue : ValuePayload::kNullableValueAddress,
                   chunk.data[value_column_->output_column]);
    }
    if (build_side.rows.has_value()) {
      for (const std::size_t column : std::views::iota(std::size_t{0}, row_types_.size())) {
        duckdb::Vector& build_column = chunk.data[row_output_columns_[column]];
        build_side.rows->Gather(state.row_addresses, all_rows, match_count, column, build_column, all_rows, nullptr);
        duckdb::FlatVector::SetSize(build_column, match_count);
      }
    }
    chunk.SetChildCardinality(match_count);
    state.returned_match_count += match_count;
  }
  if (state.returned_match_count < state.matched_rows.size()) {
    return duckdb::OperatorResultType::HAVE_MORE_OUTPUT;
  }
  state.has_probed_chunk = false;
  return duckdb::OperatorResultType::NEED_MORE_INPUT;
}

}  // namespace dse
