#include "physical_right_join.h"

#include <algorithm>   // std::max, std::ranges::copy, std::ranges::sort, std::ranges::transform
#include <array>       // std::array
#include <atomic>      // std::atomic, std::atomic_ref, std::memory_order_relaxed
#include <bit>         // std::bit_cast
#include <cassert>     // assert
#include <functional>  // std::cref, std::greater, std::identity, std::plus, std::reference_wrapper
#include <iterator>    // std::back_inserter
#include <mutex>       // std::call_once, std::mutex, std::once_flag, std::scoped_lock
#include <numeric>     // std::iota, std::transform_reduce
#include <optional>    // std::optional
#include <ranges>      // std::views::iota, std::views::take, std::views::zip
#include <span>        // std::span
#include <utility>     // std::move
#include <variant>     // std::get, std::holds_alternative
#include <vector>      // std::vector

#include "build_team.h"                        // dse::make_build_team
#include "duckdb/common/enums/memory_tag.hpp"  // duckdb::MemoryTag
#include "join_table.h"                        // dse::JoinTable, dse::build_table
#include "join_tuple.h"                        // dse::JoinKey, dse::Payload, dse::ProbeTuple, dse::get_value
#include "key_packing.h"                       // dse::KeyColumn, dse::PackedKeys
#include "key_types.h"                         // dse::NarrowTuple, dse::WideTuple
#include "row_storage.h"                       // dse::RowsOfThread, dse::gather_rows, dse::make_row_layout
#include "scan_filters.h"                      // dse::BuildKeys, dse::push_scan_filters
#include "tuple_values.h"  // dse::TuplePosition, dse::mark_nulls, dse::write_tuple_values, dse::write_values
#include "worker_team.h"   // dse::WorkerTeam

namespace dse {

namespace {

constexpr std::size_t kValueCount = BasicDenseKeyTable<WideTuple>::kValueCount;  // The values of a build row.

// The capacity of a block of build rows. It is a power of two, so that the number of a row is computed without a
// division, and the rows of one chunk fit into one block.
constexpr std::size_t kRowsPerBlock = 4096;
static_assert(kRowsPerBlock >= STANDARD_VECTOR_SIZE, "The rows of one chunk must fit into one block.");

// Represents one side of the condition `DifferentValues`.
struct ComparedValue {
  JoinKey value{};      // The value; meaningless if it is NULL.
  bool is_null{false};  // Whether the value is NULL.
};

//______________________________________________________________________________________
// Return whether the condition is true for `probe_value` and `build_value`.
bool are_different(ComparedValue probe_value, ComparedValue build_value, NullComparison null_comparison) {
  if (!probe_value.is_null && !build_value.is_null) {
    return probe_value.value != build_value.value;
  }
  return null_comparison == NullComparison::kIsValue && probe_value.is_null != build_value.is_null;
}

// Represents what the build rows with a NULL key need to know about the probe rows with a NULL key: whether one of them
// has a different compared value. Two different values are enough for this, because every value differs from one of
// them.
struct NullKeyProbeRows {
  bool has_row{false};                    // Whether there is a probe row with a NULL key.
  bool has_null_value{false};             // Whether the compared value of such a row is NULL.
  std::optional<JoinKey> first_value{};   // One compared value that is not NULL, if there is one.
  std::optional<JoinKey> second_value{};  // Another one with a different value, if there is one.

  //______________________________________________________________________________________
  // Take note of a probe row with a NULL key and the compared value `probe_value`.
  void add(ComparedValue probe_value) {
    has_row = true;
    if (probe_value.is_null) {
      has_null_value = true;
    } else if (!first_value.has_value()) {
      first_value = probe_value.value;
    } else if (*first_value != probe_value.value) {
      second_value = probe_value.value;
    }
  }

  //______________________________________________________________________________________
  // Take note of all probe rows that `other` knows.
  void add_all(const NullKeyProbeRows& other) {
    has_row = has_row || other.has_row;
    has_null_value = has_null_value || other.has_null_value;
    for (const std::optional<JoinKey>& value : {other.first_value, other.second_value}) {
      if (value.has_value()) {
        add(ComparedValue{.value = *value});
      }
    }
  }

  //______________________________________________________________________________________
  // Return whether the compared value of one of the probe rows is different from `build_value`.
  [[nodiscard]] bool has_different_value(ComparedValue build_value, NullComparison null_comparison) const {
    const auto is_different = [&](const std::optional<JoinKey>& value) {
      return value.has_value() && are_different(ComparedValue{.value = *value}, build_value, null_comparison);
    };
    return is_different(first_value) || is_different(second_value) ||
           (has_null_value && are_different(ComparedValue{.is_null = true}, build_value, null_comparison));
  }
};

//______________________________________________________________________________________
// Return the number of the build row at `position`. The numbers of a block that is not full leave a gap.
std::size_t compute_row_number(TuplePosition position) {
  return (position.block_index * kRowsPerBlock) + position.tuple_index;
}

// Represents the build rows that one thread has read, or all threads together.
struct BuildRows {
  std::vector<std::vector<WideTuple>> blocks{};  // The key and the values of every row.
  std::vector<TuplePosition> null_keys{};        // The rows whose key is NULL; their key in `blocks` is 0.
  std::optional<KeyRange> key_range{};           // The range of the other keys; empty if there is none.
  // `null_values[v]` = the rows whose value `v` is NULL.
  std::array<std::vector<TuplePosition>, kValueCount> null_values{};

  //______________________________________________________________________________________
  // Move the rows of `other` behind the ones of this object.
  void append(BuildRows other) {
    const auto move_positions = [first_block = blocks.size()](std::span<const TuplePosition> from,
                                                              std::vector<TuplePosition>& to) {
      std::ranges::transform(from, std::back_inserter(to), [first_block](TuplePosition position) {
        position.block_index += first_block;
        return position;
      });
    };
    move_positions(other.null_keys, null_keys);
    for (const auto& [from, to] : std::views::zip(other.null_values, null_values)) {
      move_positions(from, to);
    }
    if (key_range.has_value() && other.key_range.has_value()) {
      key_range->extend_by(*other.key_range);
    } else if (other.key_range.has_value()) {
      key_range = other.key_range;
    }
    std::ranges::move(other.blocks, std::back_inserter(blocks));
  }
};

// Represents the build side after all threads have finished, and before that the rows of the finished threads.
struct RightBuildSide : public duckdb::GlobalSinkState {
  std::mutex mutex{};  // Protects `rows` and `filter_state` until `Finalize`.
  BuildRows rows{};    // The build rows, which the result refers to.
  // The pinned columns of the result, if they do not fit into the build rows.
  std::optional<duckdb::TupleDataCollection> stored_rows{};
  // `null_markers[v]` = the number that stands for NULL in value `v`, if a row has NULL there.
  std::array<std::optional<Payload>, kValueCount> null_markers{};
  JoinTable<NarrowTuple> table{};  // The table from a key to the numbers of its rows; `Finalize` builds it.
  // `is_matched[n]` = 1 if row number `n` has a match, or else 0. The probe threads access it with `std::atomic_ref`.
  std::vector<std::uint8_t> is_matched{};
  std::mutex null_key_mutex{};             // Protects `null_key_probe_rows` while the probe side runs.
  NullKeyProbeRows null_key_probe_rows{};  // The probe rows with a NULL key, if such rows match each other.
  duckdb::unique_ptr<duckdb::JoinFilterGlobalState> filter_state{};  // The key range; null if no scan can be filtered.
  std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> key_bitmaps{};  // The bitmaps that the scans refer to.

  //______________________________________________________________________________________
  // Return value `value_index` of the build row at `position` for the condition `DifferentValues`.
  [[nodiscard]] ComparedValue get_build_value(TuplePosition position, std::size_t value_index) const {
    const std::uint64_t bits = collect_values(rows.blocks[position.block_index][position.tuple_index]).at(value_index);
    const std::optional<Payload>& null_marker = null_markers.at(value_index);
    return ComparedValue{.value = JoinKey{bits}, .is_null = null_marker.has_value() && null_marker->bits == bits};
  }

  //______________________________________________________________________________________
  // Mark the build rows with a NULL key that match a probe row with a NULL key under the condition `difference`.
  // Requires: all probe threads have finished, and one thread at a time calls the function.
  void mark_null_keys(const std::optional<DifferentValues>& difference) {
    if (!null_key_probe_rows.has_row) {
      return;
    }
    for (const TuplePosition position : rows.null_keys) {
      if (!difference.has_value() ||
          null_key_probe_rows.has_different_value(get_build_value(position, difference->value_index),
                                                  difference->null_comparison)) {
        is_matched[compute_row_number(position)] = 1;
      }
    }
  }
};

// Represents the part of the build side that one thread has read.
struct RightBuildPart : public duckdb::LocalSinkState {
  BuildRows rows{};                           // The rows of this thread.
  std::optional<RowsOfThread> stored_rows{};  // The columns of the result, if they do not fit into the build rows.
  PackedKeys chunk_keys{};                    // The keys of the current chunk.
  std::vector<JoinKey> valid_keys{};          // The keys of the current chunk that are not NULL.
  duckdb::SelectionVector chunk_rows{STANDARD_VECTOR_SIZE};         // The rows of the current chunk that are stored.
  duckdb::unique_ptr<duckdb::JoinFilterLocalState> filter_state{};  // The key range; null if no scan can be filtered.
  duckdb::DataChunk condition_chunk{};                              // The build columns of the conditions.
};

// Represents the progress of one thread on the probe side.
struct RightProbeState : public duckdb::CachingOperatorState {
  PackedKeys chunk_keys{};                 // The keys of the current chunk.
  PackedKeys compared_values{};            // The values of the current chunk for the condition `DifferentValues`.
  std::vector<ProbeTuple> probe_tuples{};  // The keys that are not NULL; the payload is the row in the chunk.
  AdaptiveFilterChoice filter_choice{};    // How this thread probes a bucket table.
};

// Represents the progress of all threads that return the result.
struct RightResultState : public duckdb::GlobalSourceState {
  std::atomic<std::size_t> next_block{0};  // The first block of build rows that no thread has taken.
  std::size_t block_count{};               // The number of blocks.
  std::once_flag null_keys_are_marked{};   // Lets the first thread mark the build rows with a NULL key.

  //______________________________________________________________________________________
  // Construct the state for `count` blocks.
  explicit RightResultState(std::size_t count) : block_count{count} {}

  duckdb::idx_t MaxThreads() override { return std::max(block_count, std::size_t{1}); }
};

// Represents the progress of one thread that returns the result.
struct RightResultPart : public duckdb::LocalSourceState {
  TuplePosition next_row{};  // The next row of the block that this thread has taken.
  bool has_block{false};     // Whether the thread has taken a block that is not finished.
  // `values[v]` = value `v` of the rows for one output chunk.
  std::array<std::vector<std::uint64_t>, kValueCount> values{};
  duckdb::Vector row_addresses{duckdb::LogicalType::POINTER};  // Memory for `gather_rows`.
};

//______________________________________________________________________________________
// Return tuples with the key and the number of every row of `rows` whose key is not NULL, in blocks.
std::vector<std::vector<NarrowTuple>> number_rows(const BuildRows& rows, WorkerTeam& team) {
  // `null_keys_of_block[b]` = the places of the rows of block `b` whose key is NULL.
  std::vector<std::vector<std::size_t>> null_keys_of_block(rows.blocks.size());
  for (const TuplePosition position : rows.null_keys) {
    null_keys_of_block[position.block_index].push_back(position.tuple_index);
  }
  std::vector<std::vector<NarrowTuple>> numbered_blocks(rows.blocks.size());
  team.run_jobs(rows.blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    std::vector<NarrowTuple> numbered_rows{};
    numbered_rows.reserve(rows.blocks[block_index].size());
    std::size_t row_number = compute_row_number(TuplePosition{.block_index = block_index, .tuple_index = 0});
    for (const WideTuple& row : rows.blocks[block_index]) {
      numbered_rows.push_back(NarrowTuple{.key = row.key, .payload = Payload{row_number}});
      ++row_number;
    }
    // Remove from the back, so that the places of the remaining rows stay valid.
    std::ranges::sort(null_keys_of_block[block_index], std::greater{});
    for (const std::size_t null_index : null_keys_of_block[block_index]) {
      numbered_rows[null_index] = numbered_rows.back();
      numbered_rows.pop_back();
    }
    numbered_blocks[block_index] = std::move(numbered_rows);
  });
  return numbered_blocks;
}

//______________________________________________________________________________________
// Call `on_match(probe_row, build_row_number)` for every pair of a tuple in `probe_tuples` and a build row of `table`
// with the same key. Requires: `table` is built.
template <typename OnMatch>
void visit_matches(const JoinTable<NarrowTuple>& table, std::span<const ProbeTuple> probe_tuples,
                   AdaptiveFilterChoice& filter_choice, OnMatch on_match) {
  if (std::holds_alternative<BasicDenseKeyTable<NarrowTuple>>(table)) {
    std::get<BasicDenseKeyTable<NarrowTuple>>(table).for_each_match_batched(
        probe_tuples, [&on_match](const ProbeTuple& probe_tuple, const auto& build_values) {
          on_match(probe_tuple.payload.bits, build_values.front());
        });
    return;
  }
  if (std::holds_alternative<BasicUnchainedHashTable<NarrowTuple>>(table)) {
    std::get<BasicUnchainedHashTable<NarrowTuple>>(table).for_each_match_batched(
        probe_tuples, [&on_match](const ProbeTuple& probe_tuple, Payload build_payload) {
          on_match(probe_tuple.payload.bits, build_payload.bits);
        });
    return;
  }
  assert(probe_tuples.size() <= STANDARD_VECTOR_SIZE && "The probe tuples come from one chunk.");
  // NOLINTBEGIN(cppcoreguidelines-pro-type-member-init): the first `match_count` elements are written before use.
  std::array<std::uint32_t, STANDARD_VECTOR_SIZE> matched_indices;
  std::array<std::uint64_t, STANDARD_VECTOR_SIZE> row_numbers;
  // NOLINTEND(cppcoreguidelines-pro-type-member-init)
  const std::size_t match_count = std::get<BasicBucketTable<NarrowTuple>>(table).find_unique_matches(
      probe_tuples.size(), [probe_tuples](std::size_t index) { return probe_tuples[index].key; }, matched_indices,
      {std::span{row_numbers}}, filter_choice);
  for (const auto& [matched_index, row_number] :
       std::views::zip(matched_indices, row_numbers) | std::views::take(match_count)) {
    on_match(probe_tuples[matched_index].payload.bits, row_number);
  }
}

//______________________________________________________________________________________
// Store in `state.probe_tuples` one tuple per row of `chunk` whose key in the column `probe_column` is not NULL, with
// the row as the payload. If the column can hold NULL, return the keys of the chunk, which say which rows lack one.
// Otherwise every row has a tuple, `state.chunk_keys` is neither written nor read, and nothing is returned.
[[nodiscard]] std::optional<std::reference_wrapper<const PackedKeys>> read_probe_tuples(duckdb::DataChunk& chunk,
                                                                                        duckdb::idx_t probe_column,
                                                                                        RightProbeState& state) {
  const duckdb::Vector& column = chunk.data[probe_column];
  duckdb::UnifiedVectorFormat column_format{};
  column.ToUnifiedFormat(column_format);
  if (column_format.validity.CanHaveNull()) {
    const std::array key_columns{KeyColumn{.probe_column = probe_column}};
    state.chunk_keys.read_chunk(chunk, key_columns, &KeyColumn::probe_column);
    state.probe_tuples.clear();
    state.chunk_keys.visit([&state](std::size_t row_index, JoinKey key) {
      state.probe_tuples.push_back(ProbeTuple{.key = key, .payload = Payload{row_index}});
    });
    return std::cref(state.chunk_keys);
  }
  // Optimization E127: a single key column without NULL needs no packing into `PackedKeys`.
  // Source: research/experiments/126-one-key-and-plain-adds/.
  // Evidence: research/experiments/127-one-key-and-plain-adds/.
  state.probe_tuples.resize(chunk.size());
  call_with_key_type(column.GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(column_format);
    const auto fill = [values, tuples = std::span{state.probe_tuples}](auto get_value_index) {
      for (const std::size_t row_index : std::views::iota(std::size_t{0}, tuples.size())) {
        // A single key column holds its value unchanged, and negative numbers keep their sign bits.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-signed-char-misuse)
        const auto key_bits = static_cast<std::uint64_t>(values[get_value_index(row_index)]);
        tuples[row_index] = ProbeTuple{.key = JoinKey{key_bits}, .payload = Payload{row_index}};
      }
    };
    // As in `PackedKeys` (E080), a flat column is read without the list of rows.
    if (column_format.sel->IsSet()) {
      fill([&column_format](std::size_t row_index) -> std::size_t { return column_format.sel->get_index(row_index); });
    } else {
      fill(std::identity{});
    }
  });
  return std::nullopt;
}

}  // namespace

//______________________________________________________________________________________________________________________
PhysicalRightJoin::PhysicalRightJoin(duckdb::PhysicalPlan& physical_plan, duckdb::LogicalOperator& logical_join,
                                     duckdb::JoinType join_type, JoinSides sides, RightJoinColumns join_columns,
                                     duckdb::vector<duckdb::JoinCondition> conditions,
                                     duckdb::unique_ptr<duckdb::JoinFilterPushdownInfo> scan_filters)
    : PhysicalComparisonJoin{physical_plan,         logical_join, duckdb::PhysicalOperatorType::EXTENSION,
                             std::move(conditions), join_type,    logical_join.estimated_cardinality},
      join_columns_{std::move(join_columns)} {
  assert((join_type == duckdb::JoinType::RIGHT_SEMI || join_type == duckdb::JoinType::RIGHT_ANTI) &&
         "PhysicalRightJoin returns rows of the build side only.");
  assert(join_columns_.get_first_value_index() + join_columns_.value_columns.size() <= kValueCount &&
         "The values must fit into the build tuple.");
  assert((join_type == duckdb::JoinType::RIGHT_SEMI || scan_filters == nullptr) &&
         "DuckDB sends no filters for an anti join.");
  filter_pushdown = std::move(scan_filters);
  children.push_back(sides.probe_side);
  children.push_back(sides.build_side);
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::GlobalSinkState> PhysicalRightJoin::GetGlobalSinkState(
    duckdb::ClientContext& context) const {
  auto build_side = duckdb::make_uniq<RightBuildSide>();
  if (std::holds_alternative<OutputFromRows>(join_columns_.output)) {
    build_side->stored_rows.emplace(context, make_row_layout(types), duckdb::MemoryTag::HASH_TABLE);
  }
  if (filter_pushdown != nullptr) {
    build_side->filter_state = filter_pushdown->GetGlobalState(context, *this);
  }
  return build_side;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::LocalSinkState> PhysicalRightJoin::GetLocalSinkState(
    duckdb::ExecutionContext& context) const {
  auto part = duckdb::make_uniq<RightBuildPart>();
  if (std::holds_alternative<OutputFromRows>(join_columns_.output)) {
    part->stored_rows.emplace(context.client, types);
  }
  if (filter_pushdown != nullptr) {
    part->filter_state = filter_pushdown->GetLocalState(*sink_state->Cast<RightBuildSide>().filter_state);
    duckdb::vector<duckdb::LogicalType> condition_types{};
    std::ranges::transform(conditions, std::back_inserter(condition_types),
                           [](const duckdb::JoinCondition& condition) { return condition.GetRHS().GetReturnType(); });
    part->condition_chunk.InitializeEmpty(condition_types);
  }
  return part;
}

//______________________________________________________________________________________________________________________
duckdb::SinkResultType PhysicalRightJoin::Sink(duckdb::ExecutionContext& /*context*/, duckdb::DataChunk& chunk,
                                               duckdb::OperatorSinkInput& input) const {
  auto& part = input.local_state.Cast<RightBuildPart>();
  const std::array key_columns{KeyColumn{.build_column = join_columns_.build_key_column}};
  part.chunk_keys.read_chunk(chunk, key_columns, &KeyColumn::build_column);
  part.valid_keys.clear();
  part.chunk_keys.visit([&part](std::size_t row_index, JoinKey key) {
    part.chunk_rows.set_index(part.valid_keys.size(), row_index);
    part.valid_keys.push_back(key);
  });
  // A row with a NULL key belongs to the result of an anti join, or it can match other NULL keys. It is stored behind
  // the rows with a key.
  std::size_t stored_row_count = part.valid_keys.size();
  const bool keeps_null_keys =
      join_type == duckdb::JoinType::RIGHT_ANTI || join_columns_.null_keys == NullKeys::kMatchEachOther;
  if (keeps_null_keys && stored_row_count < chunk.size()) {
    for (const std::size_t row_index : std::views::iota(std::size_t{0}, static_cast<std::size_t>(chunk.size()))) {
      if (!part.chunk_keys.can_match(row_index)) {
        part.chunk_rows.set_index(stored_row_count, row_index);
        ++stored_row_count;
      }
    }
  }
  if (stored_row_count == 0) {
    return duckdb::SinkResultType::NEED_MORE_INPUT;
  }

  if (part.filter_state != nullptr) {
    // The filters expect the build column of condition `c` in column `c`. They ignore NULL.
    duckdb::vector<duckdb::idx_t> condition_columns{join_columns_.build_key_column};
    if (join_columns_.difference.has_value()) {
      condition_columns.push_back(join_columns_.difference->build_column);
    }
    part.condition_chunk.ReferenceColumns(chunk, condition_columns);
    filter_pushdown->Sink(part.condition_chunk, *part.filter_state);
  }
  BuildRows& rows = part.rows;
  if (rows.blocks.empty() || rows.blocks.back().size() + stored_row_count > kRowsPerBlock) {
    rows.blocks.emplace_back().reserve(kRowsPerBlock);
  }
  if (!part.valid_keys.empty()) {
    const KeyRange chunk_range{part.valid_keys};
    if (rows.key_range.has_value()) {
      rows.key_range->extend_by(chunk_range);
    } else {
      rows.key_range = chunk_range;
    }
  }
  std::vector<WideTuple>& block = rows.blocks.back();
  const std::size_t first_row = block.size();
  const auto get_position = [block_index = rows.blocks.size() - 1, first_row](std::size_t index) {
    return TuplePosition{.block_index = block_index, .tuple_index = first_row + index};
  };
  block.resize(first_row + stored_row_count);
  const std::span<WideTuple> new_rows = std::span{block}.subspan(first_row);
  for (const auto& [row, key] : std::views::zip(new_rows, part.valid_keys)) {
    row.key = key;
  }
  std::ranges::transform(std::views::iota(part.valid_keys.size(), stored_row_count), std::back_inserter(rows.null_keys),
                         get_position);
  if (part.stored_rows.has_value()) {
    const std::span<const duckdb::data_ptr_t> row_addresses = part.stored_rows->append(
        chunk, std::get<OutputFromRows>(join_columns_.output).build_columns, part.chunk_rows, stored_row_count);
    for (const auto& [row, row_address] : std::views::zip(new_rows, row_addresses)) {
      row.payload = Payload{std::bit_cast<std::uintptr_t>(row_address)};
    }
  }
  std::size_t value_index = join_columns_.get_first_value_index();
  for (const duckdb::idx_t value_column : join_columns_.value_columns) {
    const std::vector<std::size_t> null_indices =
        write_tuple_values(chunk.data[value_column], part.chunk_rows, value_index, new_rows);
    std::ranges::transform(null_indices, std::back_inserter(rows.null_values[value_index]), get_position);
    ++value_index;
  }
  return duckdb::SinkResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
duckdb::SinkCombineResultType PhysicalRightJoin::Combine(duckdb::ExecutionContext& /*context*/,
                                                         duckdb::OperatorSinkCombineInput& input) const {
  auto& build_side = input.global_state.Cast<RightBuildSide>();
  auto& part = input.local_state.Cast<RightBuildPart>();
  // The pins move into the collection, so that the rows stay in memory when the part is destroyed.
  if (part.stored_rows.has_value()) {
    part.stored_rows->rows.FinalizePinState(part.stored_rows->append_state.pin_state);
  }
  const std::scoped_lock lock{build_side.mutex};
  assert(part.stored_rows.has_value() == build_side.stored_rows.has_value() && "Both states store rows, or none.");
  if (part.stored_rows.has_value() && build_side.stored_rows.has_value()) {
    build_side.stored_rows->Combine(part.stored_rows->rows);
  }
  if (part.filter_state != nullptr) {
    filter_pushdown->Combine(*build_side.filter_state, *part.filter_state);
  }
  build_side.rows.append(std::move(part.rows));
  return duckdb::SinkCombineResultType::FINISHED;
}

//______________________________________________________________________________________________________________________
duckdb::SinkFinalizeType PhysicalRightJoin::Finalize(duckdb::Pipeline& /*pipeline*/, duckdb::Event& /*event*/,
                                                     duckdb::ClientContext& context,
                                                     duckdb::OperatorSinkFinalizeInput& input) const {
  auto& build_side = input.global_state.Cast<RightBuildSide>();
  BuildRows& rows = build_side.rows;
  const std::size_t row_count =
      std::transform_reduce(rows.blocks.begin(), rows.blocks.end(), std::size_t{0}, std::plus{},
                            [](const std::vector<WideTuple>& block) { return block.size(); });
  if (row_count == 0) {
    return duckdb::SinkFinalizeType::NO_OUTPUT_POSSIBLE;
  }
  WorkerTeam team = make_build_team(context, row_count);
  // Views of the blocks, which the shared functions of the build take.
  const std::vector<std::span<WideTuple>> blocks(rows.blocks.begin(), rows.blocks.end());
  if (build_side.filter_state != nullptr) {
    const std::vector<std::span<const WideTuple>> tuple_ranges(rows.blocks.begin(), rows.blocks.end());
    // The join has one key column, whose values the keys hold unchanged.
    const std::array<KeyPart, 1> key_parts{};
    build_side.key_bitmaps = push_scan_filters(
        context, *this, *build_side.filter_state,
        BuildKeys<WideTuple>{.tuple_ranges = tuple_ranges, .tuple_count = row_count, .key_parts = key_parts}, team);
  }
  std::size_t value_index = 0;
  for (const auto& [positions, marker] : std::views::zip(rows.null_values, build_side.null_markers)) {
    if (!positions.empty()) {
      marker = mark_nulls(std::span{blocks}, std::span<const TuplePosition>{positions}, value_index, team);
    }
    ++value_index;
  }
  build_side.is_matched.assign(rows.blocks.size() * kRowsPerBlock, 0);
  const std::vector<std::vector<NarrowTuple>> numbered_blocks = number_rows(rows, team);
  const std::vector<std::span<const NarrowTuple>> numbered_ranges(numbered_blocks.begin(), numbered_blocks.end());
  build_table(std::span{numbered_ranges}, row_count - rows.null_keys.size(), rows.key_range, DuplicateKeys::kRefuse,
              team, build_side.table);
  return duckdb::SinkFinalizeType::READY;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::OperatorState> PhysicalRightJoin::GetOperatorState(
    duckdb::ExecutionContext& /*context*/) const {
  return duckdb::make_uniq<RightProbeState>();
}

//______________________________________________________________________________________________________________________
duckdb::OperatorResultType PhysicalRightJoin::ExecuteInternal(duckdb::ExecutionContext& /*context*/,
                                                              duckdb::DataChunk& input, duckdb::DataChunk& /*chunk*/,
                                                              duckdb::GlobalOperatorState& /*global_state*/,
                                                              duckdb::OperatorState& operator_state) const {
  auto& state = operator_state.Cast<RightProbeState>();
  auto& build_side = sink_state->Cast<RightBuildSide>();
  // The keys of the chunk, if a row can have none.
  const std::optional<std::reference_wrapper<const PackedKeys>> nullable_keys =
      read_probe_tuples(input, join_columns_.probe_key_column, state);

  if (join_columns_.difference.has_value()) {
    const std::array compared_columns{KeyColumn{.probe_column = join_columns_.difference->probe_column}};
    state.compared_values.read_chunk(input, compared_columns, &KeyColumn::probe_column);
  }
  const auto get_probe_value = [&state](std::size_t row_index) {
    return ComparedValue{.value = state.compared_values.get_key_or(row_index, JoinKey{0}),
                         .is_null = !state.compared_values.can_match(row_index)};
  };
  if (join_columns_.null_keys == NullKeys::kMatchEachOther && nullable_keys.has_value() &&
      state.probe_tuples.size() < input.size() && !build_side.rows.null_keys.empty()) {
    NullKeyProbeRows null_key_rows{};
    for (const std::size_t row_index : std::views::iota(std::size_t{0}, static_cast<std::size_t>(input.size()))) {
      if (!nullable_keys->get().can_match(row_index)) {
        null_key_rows.add(join_columns_.difference.has_value() ? get_probe_value(row_index) : ComparedValue{});
      }
    }
    const std::scoped_lock lock{build_side.null_key_mutex};
    build_side.null_key_probe_rows.add_all(null_key_rows);
  }

  // Mark a build row. Most rows are matched many times, so the test avoids that threads take the cache line from each
  // other. The order of the accesses does not matter: the result is read after all probe threads have finished.
  const auto mark_row = [&build_side](std::size_t row_number) {
    const std::atomic_ref<std::uint8_t> is_matched{build_side.is_matched[row_number]};
    if (is_matched.load(std::memory_order_relaxed) == 0) {
      is_matched.store(1, std::memory_order_relaxed);
    }
  };
  if (!join_columns_.difference.has_value()) {
    visit_matches(build_side.table, state.probe_tuples, state.filter_choice,
                  [&mark_row](std::size_t /*probe_row*/, std::size_t row_number) { mark_row(row_number); });
    return duckdb::OperatorResultType::NEED_MORE_INPUT;
  }

  const DifferentValues& difference = *join_columns_.difference;
  visit_matches(
      build_side.table, state.probe_tuples, state.filter_choice, [&](std::size_t probe_row, std::size_t row_number) {
        const TuplePosition position{.block_index = row_number / kRowsPerBlock,
                                     .tuple_index = row_number % kRowsPerBlock};
        if (are_different(get_probe_value(probe_row), build_side.get_build_value(position, difference.value_index),
                          difference.null_comparison)) {
          mark_row(row_number);
        }
      });
  return duckdb::OperatorResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::GlobalSourceState> PhysicalRightJoin::GetGlobalSourceState(
    duckdb::ClientContext& /*context*/) const {
  return duckdb::make_uniq<RightResultState>(sink_state->Cast<RightBuildSide>().rows.blocks.size());
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::LocalSourceState> PhysicalRightJoin::GetLocalSourceState(
    duckdb::ExecutionContext& /*context*/, duckdb::GlobalSourceState& /*global_state*/) const {
  return duckdb::make_uniq<RightResultPart>();
}

//______________________________________________________________________________________________________________________
duckdb::SourceResultType PhysicalRightJoin::GetDataInternal(duckdb::ExecutionContext& /*context*/,
                                                            duckdb::DataChunk& chunk,
                                                            duckdb::OperatorSourceInput& input) const {
  auto& build_side = sink_state->Cast<RightBuildSide>();
  auto& result = input.global_state.Cast<RightResultState>();
  auto& part = input.local_state.Cast<RightResultPart>();
  std::call_once(result.null_keys_are_marked,
                 [this, &build_side] { build_side.mark_null_keys(join_columns_.difference); });
  const std::uint8_t returned_mark = join_type == duckdb::JoinType::RIGHT_SEMI ? 1 : 0;
  std::ranges::for_each(part.values, [](auto& value_list) { value_list.clear(); });
  std::size_t returned_row_count = 0;
  while (returned_row_count < STANDARD_VECTOR_SIZE) {
    if (!part.has_block) {
      const std::size_t block_index = result.next_block.fetch_add(1, std::memory_order_relaxed);
      if (block_index >= result.block_count) {
        break;
      }
      part.next_row = TuplePosition{.block_index = block_index, .tuple_index = 0};
      part.has_block = true;
    }
    const std::vector<WideTuple>& block = build_side.rows.blocks[part.next_row.block_index];
    while (part.next_row.tuple_index < block.size() && returned_row_count < STANDARD_VECTOR_SIZE) {
      if (build_side.is_matched[compute_row_number(part.next_row)] == returned_mark) {
        for (const auto& [value_list, value] :
             std::views::zip(part.values, collect_values(block[part.next_row.tuple_index]))) {
          value_list.push_back(value);
        }
        ++returned_row_count;
      }
      ++part.next_row.tuple_index;
    }
    part.has_block = part.next_row.tuple_index < block.size();
  }
  if (build_side.stored_rows.has_value()) {
    duckdb::vector<duckdb::idx_t> output_columns(types.size());
    std::iota(output_columns.begin(), output_columns.end(), duckdb::idx_t{0});
    gather_rows(*build_side.stored_rows, part.values.front(), output_columns, part.row_addresses, chunk);
  } else {
    const std::size_t column_count = std::get<OutputFromValues>(join_columns_.output).column_count;
    for (const std::size_t column : std::views::iota(std::size_t{0}, column_count)) {
      write_values(part.values.at(column), build_side.null_markers.at(column), chunk.data[column]);
    }
  }
  chunk.SetChildCardinality(returned_row_count);
  return returned_row_count == 0 ? duckdb::SourceResultType::FINISHED : duckdb::SourceResultType::HAVE_MORE_OUTPUT;
}

}  // namespace dse
