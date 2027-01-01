#include "physical_dense_aggregate.h"

#include <algorithm>    // std::min, std::ranges::all_of, std::ranges::transform
#include <array>        // std::array
#include <atomic>       // std::atomic, std::memory_order_relaxed
#include <bit>          // std::countr_zero
#include <cassert>      // assert
#include <cstddef>      // std::size_t
#include <functional>   // std::equal_to, std::not_equal_to, std::less(_equal), std::greater(_equal), std::identity
#include <mutex>        // std::mutex
#include <optional>     // std::optional
#include <ranges>       // std::views::iota, std::views::zip
#include <span>         // std::span
#include <string>       // std::to_string
#include <type_traits>  // std::is_same_v
#include <utility>      // std::move

#include "dense_groups.h"  // dse::ConcurrentBitmap, dse::ConcurrentSums, dse::AtomicAdditions, dse::LockedAdditions
#include "duckdb/parallel/task_scheduler.hpp"  // duckdb::TaskScheduler
#include "key_types.h"                         // dse::call_with_key_type

namespace dse {

namespace {

// The group of the rows whose key is NULL lies behind the groups of all possible keys, which have the distance of the
// key from the smallest one as their number.

// Represents the results of one function for all groups.
struct FunctionResults {
  ConcurrentSums sums;                          // The sum or the count of every group.
  std::optional<ConcurrentBitmap> has_value{};  // For a sum: the groups with a value that is not NULL.

  //______________________________________________________________________________________
  // Construct the results of `function` for `group_count` groups without a row.
  FunctionResults(const DenseAggregateFunction& function, std::size_t group_count) : sums{group_count} {
    if (std::holds_alternative<SumValues>(function)) {
      has_value.emplace(group_count);
    }
  }
};

// Represents the groups while all threads add rows to them, and afterwards for the result.
struct DenseGroups : public duckdb::GlobalSinkState {
  ConcurrentBitmap has_row;                // The groups that exist.
  std::vector<FunctionResults> results{};  // One element per function.
  // Present if the scheduler has 1 thread when this state is made. Then every chunk is added with `LockedAdditions` on
  // this mutex, or else every chunk is added with `AtomicAdditions`.
  std::optional<std::mutex> plain_addition_mutex{};

  //______________________________________________________________________________________
  // Construct `group_count` groups without a row.
  DenseGroups(const std::vector<DenseAggregateFunction>& functions, std::size_t group_count) : has_row{group_count} {
    results.reserve(functions.size());
    for (const DenseAggregateFunction& function : functions) {
      results.emplace_back(function, group_count);
    }
  }
};

// Represents rows of a chunk that follow each other and belong to the same group.
struct GroupRun {
  std::size_t group{};      // The number of the group.
  std::size_t first_row{};  // The first row.
  std::size_t end_row{};    // The row behind the last one.
};

// Represents the memory of one thread that adds rows.
struct DenseInputPart : public duckdb::LocalSinkState {
  std::vector<GroupRun> runs{};  // The runs of the current chunk.
};

// Represents the progress of all threads that return the result.
struct DenseResultState : public duckdb::GlobalSourceState {
  std::atomic<std::size_t> next_word{0};  // The first word of `has_row` that no thread has taken.
  std::size_t word_count{};               // The number of words.

  //______________________________________________________________________________________
  // Construct the state for `count` words.
  explicit DenseResultState(std::size_t count) : word_count{count} {}

  duckdb::idx_t MaxThreads() override;
};

constexpr std::size_t kWordsPerStep = 1024;  // The words that a thread takes at once: 65'536 possible keys.

//______________________________________________________________________________________
// Return the number of threads that find work.
duckdb::idx_t DenseResultState::MaxThreads() { return (word_count / kWordsPerStep) + 1; }

// Represents the progress of one thread that returns the result.
struct DenseResultPart : public duckdb::LocalSourceState {
  std::size_t word_index{0};          // The current word.
  std::size_t end_word{0};            // The word behind the last one that this thread has taken.
  std::uint64_t remaining_bits{0};    // The groups of the current word that are not returned yet.
  std::vector<std::size_t> groups{};  // The groups of the current chunk.
};

//______________________________________________________________________________________
// Call `function(get_value_index, is_valid)` for a column of the format `column`: `get_value_index(r)` is the index of
// the value of row `r`, and `is_valid(i)` is whether the value with the index `i` is not NULL.
//
// Optimization E084: the function is compiled once per case, so that plain columns pay neither for the list of rows nor
// for NULL. Evidence: research/experiments/084-dense-aggregate-loops/.
template <typename Function>
void call_with_row_access(const duckdb::UnifiedVectorFormat& column, Function function) {
  const auto get_listed_index = [&column](std::size_t row_index) -> std::size_t {
    return column.sel->get_index(row_index);
  };
  const auto is_always_valid = [](std::size_t /*value_index*/) { return true; };
  if (column.validity.CanHaveNull()) {
    function(get_listed_index, [&column](std::size_t value_index) { return column.validity.RowIsValid(value_index); });
  } else if (column.sel->IsSet()) {
    function(get_listed_index, is_always_valid);
  } else {
    function(std::identity{}, is_always_valid);
  }
}

//______________________________________________________________________________________
// Store in `runs` the runs of the rows in `chunk`.
void find_runs(duckdb::DataChunk& chunk, const DenseGroupKey& key, std::vector<GroupRun>& runs) {
  runs.clear();
  const std::size_t row_count = chunk.size();
  if (row_count == 0) {
    return;
  }
  const duckdb::Vector& key_vector = chunk.data[key.column];
  duckdb::UnifiedVectorFormat key_column{};
  key_vector.ToUnifiedFormat(key_column);
  call_with_key_type(key_vector.GetType().InternalType(), [&]<typename T>() {
    // DuckDB hands out a raw pointer without a length: a dictionary can hold more values than a chunk has rows.
    const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(key_column);
    call_with_row_access(key_column, [&runs, key, values, row_count](auto get_value_index, auto is_valid) {
      const auto get_group = [&](std::size_t row_index) -> std::size_t {
        const std::size_t value_index = get_value_index(row_index);
        if (!is_valid(value_index)) {
          return key.span + 1;
        }
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-signed-char-misuse)
        const std::uint64_t group = static_cast<std::uint64_t>(values[value_index]) - key.smallest_value;
        if (group > key.span) {
          // A wrong range would write outside of the arrays, so this is checked in every build.
          throw duckdb::InternalException("DENSE_AGGREGATE got a key outside of the range in DuckDB's statistics.");
        }
        return group;
      };
      GroupRun run{.group = get_group(0), .first_row = 0, .end_row = row_count};
      for (const std::size_t row_index : std::views::iota(std::size_t{1}, row_count)) {
        const std::size_t group = get_group(row_index);
        if (group != run.group) {
          runs.push_back(GroupRun{.group = run.group, .first_row = run.first_row, .end_row = row_index});
          run = GroupRun{.group = group, .first_row = row_index, .end_row = row_count};
        }
      }
      runs.push_back(run);
    });
  });
}

//______________________________________________________________________________________
// Add the number of the valid rows of every run to its group.
template <WordAdditions Additions>
void count_values(duckdb::Vector& column, [[maybe_unused]] std::size_t row_count, std::span<const GroupRun> runs,
                  const Additions& additions, FunctionResults& results) {
  duckdb::UnifiedVectorFormat column_format{};
  column.ToUnifiedFormat(column_format);
  const bool can_have_null = column_format.validity.CanHaveNull();
  for (const GroupRun& run : runs) {
    assert(run.end_row <= row_count && "A run must end inside of the chunk.");
    std::int64_t value_count = static_cast<std::int64_t>(run.end_row - run.first_row);
    if (can_have_null) {
      for (const std::size_t row_index : std::views::iota(run.first_row, run.end_row)) {
        value_count -= column_format.validity.RowIsValid(column_format.sel->get_index(row_index)) ? 0 : 1;
      }
    }
    if (value_count != 0) {
      results.sums.add(run.group, value_count, additions);
    }
  }
}

//______________________________________________________________________________________
// Add the values of type `T` of every run to its group.
template <typename T, WordAdditions Additions>
void sum_values(duckdb::Vector& column, std::span<const GroupRun> runs, const Additions& additions,
                FunctionResults& results) {
  duckdb::UnifiedVectorFormat column_format{};
  column.ToUnifiedFormat(column_format);
  const T* const values = duckdb::UnifiedVectorFormat::GetData<T>(column_format);
  call_with_row_access(column_format, [runs, &additions, &results, values](auto get_value_index, auto is_valid) {
    for (const GroupRun& run : runs) {
      std::int64_t run_sum = 0;
      bool has_value = false;
      for (const std::size_t row_index : std::views::iota(run.first_row, run.end_row)) {
        const std::size_t value_index = get_value_index(row_index);
        if (!is_valid(value_index)) {
          continue;
        }
        has_value = true;
        const std::int64_t value = values[value_index];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        std::int64_t longer_sum = 0;
        if (__builtin_add_overflow(run_sum, value, &longer_sum)) {
          results.sums.add(run.group, run_sum, additions);
          longer_sum = value;
        }
        run_sum = longer_sum;
      }
      if (has_value) {
        results.sums.add(run.group, run_sum, additions);
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): a sum has the bitmap.
        results.has_value.value().add(run.group, additions);
      }
    }
  });
}

//______________________________________________________________________________________
// Add the rows of `runs`, which are the runs of `chunk`, to `groups` with `additions`.
template <WordAdditions Additions>
void add_runs(duckdb::DataChunk& chunk, const std::vector<DenseAggregateFunction>& functions,
              std::span<const GroupRun> runs, const Additions& additions, DenseGroups& groups) {
  for (const GroupRun& run : runs) {
    groups.has_row.add(run.group, additions);
  }
  for (const auto& [function, results] : std::views::zip(functions, groups.results)) {
    if (std::holds_alternative<CountRows>(function)) {
      for (const GroupRun& run : runs) {
        results.sums.add(run.group, static_cast<std::int64_t>(run.end_row - run.first_row), additions);
      }
    } else if (std::holds_alternative<CountValues>(function)) {
      count_values(chunk.data[std::get<CountValues>(function).column], chunk.size(), runs, additions, results);
    } else {
      duckdb::Vector& column = chunk.data[std::get<SumValues>(function).column];
      if (column.GetType().InternalType() == duckdb::PhysicalType::INT32) {
        sum_values<std::int32_t>(column, runs, additions, results);
      } else {
        sum_values<std::int64_t>(column, runs, additions, results);
      }
    }
  }
}

//______________________________________________________________________________________
// Represents some of the groups of one word of the bitmaps.
struct WordGroups {
  std::size_t word_index{};  // The word.
  std::uint64_t bits{};      // Bit `i` stands for the group `word_index * kBitsPerWord + i`.
};

//______________________________________________________________________________________
// Return the bits of `candidates` for whose group `compare(result, bound)` holds, where the result of a group is its
// integer in `sums`. The comparison is a type, so that the loop neither branches on it nor on its outcome.
template <typename Compare>
std::uint64_t select_matching(const ConcurrentSums& sums, duckdb::hugeint_t bound, WordGroups candidates,
                              Compare compare) {
  const std::size_t first_group = candidates.word_index * ConcurrentBitmap::kBitsPerWord;
  std::uint64_t selected = 0;
  for (std::uint64_t untested = candidates.bits; untested != 0; untested &= untested - 1) {
    const int bit = std::countr_zero(untested);
    selected |= std::uint64_t{compare(sums.get_sum(first_group + static_cast<std::size_t>(bit)), bound)} << bit;
  }
  return selected;
}

//______________________________________________________________________________________
// Return the bits of `candidates` whose group meets `condition`.
std::uint64_t select_groups(const DenseGroups& groups, const GroupCondition& condition, WordGroups candidates) {
  assert(condition.function_index < groups.results.size() && "A condition names a function that does not exist.");
  const FunctionResults& results = groups.results[condition.function_index];
  // The sum of no value is NULL, and a comparison with NULL is not true.
  if (results.has_value.has_value()) {
    candidates.bits &= results.has_value->get_words()[candidates.word_index];
  }
  const auto select = [&](auto compare) { return select_matching(results.sums, condition.bound, candidates, compare); };
  switch (condition.comparison) {
    case GroupComparison::kEqual:
      return select(std::equal_to<>{});
    case GroupComparison::kNotEqual:
      return select(std::not_equal_to<>{});
    case GroupComparison::kLess:
      return select(std::less<>{});
    case GroupComparison::kLessOrEqual:
      return select(std::less_equal<>{});
    case GroupComparison::kGreater:
      return select(std::greater<>{});
    case GroupComparison::kGreaterOrEqual:
      return select(std::greater_equal<>{});
  }
  assert(false && "A condition has a comparison that does not exist.");
  return 0;
}

//______________________________________________________________________________________
// Collect in `part.groups` the next groups that exist and meet all `conditions`, at most as many as fit into one chunk.
void collect_groups(const DenseGroups& groups, std::span<const GroupCondition> conditions, DenseResultState& state,
                    DenseResultPart& part) {
  const std::span<const std::uint64_t> words = groups.has_row.get_words();
  part.groups.clear();
  while (part.groups.size() < STANDARD_VECTOR_SIZE) {
    if (part.remaining_bits != 0) {
      part.groups.push_back((part.word_index * ConcurrentBitmap::kBitsPerWord) +
                            static_cast<std::size_t>(std::countr_zero(part.remaining_bits)));
      part.remaining_bits &= part.remaining_bits - 1;
      continue;
    }
    ++part.word_index;
    if (part.word_index >= part.end_word) {
      part.word_index = state.next_word.fetch_add(kWordsPerStep, std::memory_order_relaxed);
      if (part.word_index >= state.word_count) {
        // The part stays finished if DuckDB asks again.
        part.end_word = 0;
        return;
      }
      part.end_word = std::min(part.word_index + kWordsPerStep, state.word_count);
    }
    part.remaining_bits = words[part.word_index];
    for (const GroupCondition& condition : conditions) {
      part.remaining_bits =
          select_groups(groups, condition, {.word_index = part.word_index, .bits = part.remaining_bits});
    }
  }
}

//______________________________________________________________________________________
// Write the sum of every group in `groups` to `column`, or NULL if `has_value` does not contain the group.
void write_sums(const ConcurrentSums& sums, const ConcurrentBitmap& has_value, std::span<const std::size_t> groups,
                duckdb::Vector& column) {
  const std::span<duckdb::hugeint_t> output{duckdb::FlatVector::GetDataMutable<duckdb::hugeint_t>(column),
                                            groups.size()};
  duckdb::idx_t row_index = 0;
  for (const auto& [sum, group] : std::views::zip(output, groups)) {
    sum = sums.get_sum(group);
    if (!has_value.contains(group)) {
      duckdb::FlatVector::SetNull(column, row_index, true);
    }
    ++row_index;
  }
}

}  // namespace

//______________________________________________________________________________________________________________________
PhysicalDenseAggregate::PhysicalDenseAggregate(duckdb::PhysicalPlan& physical_plan,
                                               duckdb::vector<duckdb::LogicalType> types,
                                               duckdb::PhysicalOperator& input, DenseGroupKey key,
                                               std::vector<DenseAggregateFunction> functions,
                                               std::vector<GroupCondition> conditions,
                                               duckdb::idx_t estimated_cardinality)
    : PhysicalOperator{physical_plan, duckdb::PhysicalOperatorType::EXTENSION, std::move(types), estimated_cardinality},
      key_{key},
      functions_{std::move(functions)},
      conditions_{std::move(conditions)} {
  assert(std::ranges::all_of(
             conditions_,
             [this](const GroupCondition& condition) { return condition.function_index < functions_.size(); }) &&
         "A condition names a function that does not exist.");
  assert(this->types.size() == functions_.size() + 1 && "The result has the key and one column per function.");
  children.push_back(input);
}

//______________________________________________________________________________________________________________________
duckdb::InsertionOrderPreservingMap<duckdb::string> PhysicalDenseAggregate::ParamsToString() const {
  duckdb::InsertionOrderPreservingMap<duckdb::string> parameters{};
  if (!conditions_.empty()) {
    parameters["Group Conditions"] = std::to_string(conditions_.size());
  }
  return parameters;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::GlobalSinkState> PhysicalDenseAggregate::GetGlobalSinkState(
    duckdb::ClientContext& context) const {
  // One group per possible key and one for NULL.
  auto groups = duckdb::make_uniq<DenseGroups>(functions_, key_.span + 2);
  // Optimization E127: one thread adds without locked instructions.
  // Source: Intel 64 and IA-32 Architectures Software Developer's Manual, volume 3, "Locked Atomic Operations".
  // Evidence: research/experiments/127-one-key-and-plain-adds/.
  if (duckdb::TaskScheduler::GetScheduler(context).NumberOfThreads() == 1) {
    groups->plain_addition_mutex.emplace();
  }
  return groups;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::LocalSinkState> PhysicalDenseAggregate::GetLocalSinkState(
    duckdb::ExecutionContext& /*context*/) const {
  return duckdb::make_uniq<DenseInputPart>();
}

//______________________________________________________________________________________________________________________
duckdb::SinkResultType PhysicalDenseAggregate::Sink(duckdb::ExecutionContext& /*context*/, duckdb::DataChunk& chunk,
                                                    duckdb::OperatorSinkInput& input) const {
  auto& groups = input.global_state.Cast<DenseGroups>();
  auto& runs = input.local_state.Cast<DenseInputPart>().runs;
  find_runs(chunk, key_, runs);
  if (groups.plain_addition_mutex.has_value()) {
    add_runs(chunk, functions_, runs, LockedAdditions{*groups.plain_addition_mutex}, groups);
  } else {
    add_runs(chunk, functions_, runs, AtomicAdditions{}, groups);
  }
  return duckdb::SinkResultType::NEED_MORE_INPUT;
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::GlobalSourceState> PhysicalDenseAggregate::GetGlobalSourceState(
    duckdb::ClientContext& /*context*/) const {
  return duckdb::make_uniq<DenseResultState>(sink_state->Cast<DenseGroups>().has_row.get_words().size());
}

//______________________________________________________________________________________________________________________
duckdb::unique_ptr<duckdb::LocalSourceState> PhysicalDenseAggregate::GetLocalSourceState(
    duckdb::ExecutionContext& /*context*/, duckdb::GlobalSourceState& /*global_state*/) const {
  return duckdb::make_uniq<DenseResultPart>();
}

//______________________________________________________________________________________________________________________
duckdb::SourceResultType PhysicalDenseAggregate::GetDataInternal(duckdb::ExecutionContext& /*context*/,
                                                                 duckdb::DataChunk& chunk,
                                                                 duckdb::OperatorSourceInput& input) const {
  const auto& groups = sink_state->Cast<DenseGroups>();
  auto& part = input.local_state.Cast<DenseResultPart>();
  collect_groups(groups, conditions_, input.global_state.Cast<DenseResultState>(), part);
  if (part.groups.empty()) {
    return duckdb::SourceResultType::FINISHED;
  }

  duckdb::Vector& key_column = chunk.data[0];
  call_with_key_type(key_column.GetType().InternalType(), [&]<typename T>() {
    const std::span<T> keys{duckdb::FlatVector::GetDataMutable<T>(key_column), part.groups.size()};
    std::ranges::transform(part.groups, keys.begin(),
                           [this](std::size_t group) { return static_cast<T>(key_.smallest_value + group); });
  });
  // Only the last group can be the one of NULL.
  if (part.groups.back() == key_.span + 1) {
    duckdb::FlatVector::SetNull(key_column, part.groups.size() - 1, true);
  }
  duckdb::FlatVector::SetSize(key_column, part.groups.size());

  duckdb::idx_t output_column = 1;
  for (const FunctionResults& results : groups.results) {
    duckdb::Vector& column = chunk.data[output_column];
    if (results.has_value.has_value()) {
      write_sums(results.sums, results.has_value.value(), part.groups, column);
    } else {
      const std::span<std::int64_t> counts{duckdb::FlatVector::GetDataMutable<std::int64_t>(column),
                                           part.groups.size()};
      std::ranges::transform(part.groups, counts.begin(), [&results](std::size_t group) {
        return static_cast<std::int64_t>(results.sums.get_sum(group).lower);
      });
    }
    duckdb::FlatVector::SetSize(column, part.groups.size());
    ++output_column;
  }
  chunk.SetChildCardinality(part.groups.size());
  return duckdb::SourceResultType::HAVE_MORE_OUTPUT;
}

}  // namespace dse
