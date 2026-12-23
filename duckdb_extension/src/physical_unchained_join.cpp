#include "physical_unchained_join.h"

#include <algorithm>  // std::min, std::ranges::move
#include <bit>        // std::bit_cast
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint64_t, std::uintptr_t
#include <iterator>   // std::back_inserter
#include <mutex>      // std::mutex, std::scoped_lock
#include <optional>   // std::optional
#include <ranges>     // std::views::iota
#include <span>       // std::span
#include <utility>    // std::move
#include <vector>     // std::vector

#include "duckdb/common/enums/memory_tag.hpp"                 // duckdb::MemoryTag
#include "duckdb/common/types/row/tuple_data_collection.hpp"  // duckdb::TupleDataCollection
#include "duckdb/parallel/task_scheduler.hpp"                 // duckdb::TaskScheduler
#include "join_tuple.h"                                       // dse::ProbeTuple, dse::SizedBuildTuple
#include "key_types.h"                                        // dse::RowTuple, dse::call_with_key_type
#include "partition_count.h"                                  // dse::PartitionCount
#include "partitioned_build_side.h"                           // dse::BasicPartitionedBuildSide
#include "scan_filters.h"                                     // dse::push_scan_filters
#include "unchained_hash_table.h"                             // dse::BasicUnchainedHashTable
#include "worker_team.h"                                      // dse::WorkerTeam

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
duckdb::shared_ptr<duckdb::TupleDataLayout> make_row_layout(const duckdb::vector<duckdb::LogicalType>& column_types) {
  auto layout = duckdb::make_shared_ptr<duckdb::TupleDataLayout>();
  layout->Initialize(column_types, duckdb::TupleDataValidityType::CAN_HAVE_NULL_VALUES);
  return layout;
}

// Represents the build side after all threads have finished, and before that the parts of the finished threads.
struct BuildSideState : public duckdb::GlobalSinkState {
  std::mutex mutex{};                                 // Protects the other members until `Finalize`.
  duckdb::TupleDataCollection rows;                   // The output columns of all build rows, pinned in memory.
  std::vector<std::vector<RowTuple>> tuple_blocks{};  // The build tuples of all finished threads.
  duckdb::unique_ptr<duckdb::JoinFilterGlobalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::unique_ptr<duckdb::PrefixRangeFilter> key_bitmap{};        // The bitmap that the scans refer to; can be null.
  std::optional<RowTable> table{};                                   // The table; has a value after `Finalize`.

  //______________________________________________________________________________________
  // Construct an empty build side for rows with the layout `layout`.
  BuildSideState(duckdb::ClientContext& context, duckdb::shared_ptr<duckdb::TupleDataLayout> layout)
      : rows{context, std::move(layout), duckdb::MemoryTag::HASH_TABLE} {}
};

// Represents the part of the build side that one thread has read.
struct BuildPartState : public duckdb::LocalSinkState {
  duckdb::TupleDataCollection rows;                          // The output columns of the rows of this thread.
  duckdb::TupleDataAppendState append_state{};               // The place in `rows` where the next rows go.
  std::vector<std::vector<RowTuple>> tuple_blocks{};         // One tuple per row; only the last block has free places.
  std::vector<JoinKey> chunk_keys{};                         // The keys of the current chunk that are not NULL.
  duckdb::SelectionVector chunk_rows{STANDARD_VECTOR_SIZE};  // `chunk_rows[i]` = the row of `chunk_keys[i]`.
  duckdb::unique_ptr<duckdb::JoinFilterLocalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::DataChunk key_chunk{};                                    // The key column of the current chunk.
  duckdb::DataChunk output_columns{};                               // The output columns of the current chunk.

  //______________________________________________________________________________________
  // Construct an empty part for rows with columns of the types `column_types`.
  BuildPartState(duckdb::ClientContext& context, const duckdb::vector<duckdb::LogicalType>& column_types)
      : rows{context, make_row_layout(column_types), duckdb::MemoryTag::HASH_TABLE} {
    // The rows stay pinned, so that their addresses remain valid until the query ends.
    rows.InitializeAppend(append_state, duckdb::TupleDataPinProperties::KEEP_EVERYTHING_PINNED);
    output_columns.InitializeEmpty(column_types);
  }
};

// Represents the progress of one thread on the probe side.
struct ProbeState : public duckdb::CachingOperatorState {
  std::vector<ProbeTuple> probe_tuples{};     // The keys of the current chunk; the payload is the row in the chunk.
  std::vector<std::uint32_t> matched_rows{};  // `matched_rows[m]` = the probe row of match `m`.
  std::vector<std::uintptr_t>
      matched_addresses{};              // `matched_addresses[m]` = the address of the build row of match `m`.
  std::size_t returned_match_count{0};  // The number of matches that were already returned.
  bool has_probed_chunk{false};         // Whether the matches belong to the current chunk.
  duckdb::Vector row_addresses{duckdb::LogicalType::POINTER};  // The addresses for one output chunk.
};

//______________________________________________________________________________________
// Return the table over the tuples of all `tuple_blocks`, which hold `tuple_count` tuples together, built by `team`.
RowTable build_table(const std::vector<std::vector<RowTuple>>& tuple_blocks, std::size_t tuple_count,
                     WorkerTeam& team) {
  // The best or nearly the best count for 7 and 72 million tuples. Evidence: research/experiments/030-*/final/.
  constexpr std::size_t kPartitionCount = 1024;
  if (team.get_worker_count() > 1) {
    const BasicPartitionedBuildSide<RowTuple> build_side{tuple_blocks, PartitionCount::round_up(kPartitionCount), team};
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
  state.matched_addresses.clear();
  state.returned_match_count = 0;
  visit_keys(input, key_column_index, [&state](std::size_t row_index, JoinKey key) {
    state.probe_tuples.push_back(ProbeTuple{.key = key, .payload = Payload{row_index}});
  });
  table.for_each_match_batched(state.probe_tuples, [&state](const ProbeTuple& probe_tuple, Payload build_payload) {
    state.matched_rows.push_back(static_cast<std::uint32_t>(probe_tuple.payload.bits));
    state.matched_addresses.push_back(build_payload.bits);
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
  for (const duckdb::idx_t column_index : join_columns_.build_output_columns) {
    build_types_.push_back(sides.build_side.get().GetTypes()[column_index]);
  }
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::GlobalSinkState> PhysicalUnchainedJoin::GetGlobalSinkState(
    duckdb::ClientContext& context) const {
  auto build_side = duckdb::make_uniq<BuildSideState>(context, make_row_layout(build_types_));
  if (filter_pushdown != nullptr) {
    build_side->filter_state = filter_pushdown->GetGlobalState(context, *this);
  }
  return build_side;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::LocalSinkState> PhysicalUnchainedJoin::GetLocalSinkState(
    duckdb::ExecutionContext& context) const {
  auto part = duckdb::make_uniq<BuildPartState>(context.client, build_types_);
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
  part.output_columns.ReferenceColumns(chunk, join_columns_.build_output_columns);
  part.rows.Append(part.append_state, part.output_columns, part.chunk_rows, part.chunk_keys.size());
  // `Append` leaves the address of every new row in the append state.
  const std::span<const duckdb::data_ptr_t> row_addresses{
      duckdb::FlatVector::GetData<duckdb::data_ptr_t>(part.append_state.chunk_state.row_locations),
      part.chunk_keys.size()};
  if (part.tuple_blocks.empty() || part.tuple_blocks.back().size() + part.chunk_keys.size() > kTuplesPerBlock) {
    part.tuple_blocks.emplace_back().reserve(kTuplesPerBlock);
  }
  std::vector<RowTuple>& tuple_block = part.tuple_blocks.back();
  for (const std::size_t key_index : std::views::iota(std::size_t{0}, part.chunk_keys.size())) {
    tuple_block.push_back(RowTuple{.key = part.chunk_keys[key_index],
                                   .payload = Payload{std::bit_cast<std::uintptr_t>(row_addresses[key_index])}});
  }
  return duckdb::SinkResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
duckdb::SinkCombineResultType PhysicalUnchainedJoin::Combine(duckdb::ExecutionContext& /*context*/,
                                                             duckdb::OperatorSinkCombineInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState>();
  auto& part = input.local_state.Cast<BuildPartState>();
  // The pins move into the collection, so that the rows stay in memory when the part is destroyed.
  part.rows.FinalizePinState(part.append_state.pin_state);
  const std::scoped_lock lock{build_side.mutex};
  if (part.filter_state != nullptr) {
    filter_pushdown->Combine(*build_side.filter_state, *part.filter_state);
  }
  build_side.rows.Combine(part.rows);
  std::ranges::move(part.tuple_blocks, std::back_inserter(build_side.tuple_blocks));
  return duckdb::SinkCombineResultType::FINISHED;
}

//______________________________________________________________________________________________________________________
duckdb::SinkFinalizeType PhysicalUnchainedJoin::Finalize(duckdb::Pipeline& /*pipeline*/, duckdb::Event& /*event*/,
                                                         duckdb::ClientContext& context,
                                                         duckdb::OperatorSinkFinalizeInput& input) const {
  auto& build_side = input.global_state.Cast<BuildSideState>();
  const std::size_t row_count = build_side.rows.Count();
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
  build_side.table.emplace(build_table(build_side.tuple_blocks, row_count, team));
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
      row_addresses[output_index] =
          std::bit_cast<duckdb::data_ptr_t>(state.matched_addresses[first_match + output_index]);
    }
    const std::size_t probe_column_count = join_columns_.probe_output_columns.size();
    for (const std::size_t column : std::views::iota(std::size_t{0}, probe_column_count)) {
      chunk.data[column].Slice(input.data[join_columns_.probe_output_columns[column]], probe_rows, match_count);
    }
    const duckdb::SelectionVector& all_rows = *duckdb::FlatVector::IncrementalSelectionVector();
    for (const std::size_t column : std::views::iota(std::size_t{0}, build_types_.size())) {
      duckdb::Vector& build_column = chunk.data[probe_column_count + column];
      build_side.rows.Gather(state.row_addresses, all_rows, match_count, column, build_column, all_rows, nullptr);
      duckdb::FlatVector::SetSize(build_column, match_count);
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
