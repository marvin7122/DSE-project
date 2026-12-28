#include "scan_filters.h"

#include <algorithm>   // std::max, std::min, std::ranges::all_of, std::ranges::any_of, std::ranges::transform
#include <bit>         // std::popcount
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <functional>  // std::plus
#include <numeric>     // std::transform_reduce
#include <optional>    // std::optional
#include <ranges>      // std::views::iota
#include <utility>     // std::move

#include "dense_groups.h"                                           // dse::ConcurrentBitmap
#include "duckdb/common/vector_operations/vector_operations.hpp"    // duckdb::VectorOperations
#include "duckdb/optimizer/runtime_filter_cast.hpp"                 // duckdb::RuntimeFilterCastUtil
#include "duckdb/planner/expression/bound_function_expression.hpp"  // duckdb::BoundFunctionExpression
#include "duckdb/planner/filter/expression_filter.hpp"              // duckdb::ExpressionFilter
#include "duckdb/planner/table_filter_set.hpp"                      // duckdb::DynamicTableFilterSet

namespace dse {

namespace {

// Represents the smallest and the largest build key.
struct KeyRange {
  duckdb::Value smallest_key;
  duckdb::Value largest_key;
};

// Represents one key column of the build side for which a bitmap or a Bloom filter can be made.
struct FilterColumn {
  duckdb::idx_t filter_index{};    // The number by which DuckDB's filters name the condition of the column.
  KeyPart part{};                  // The place of the column in the keys of the build tuples.
  duckdb::LogicalType key_type{};  // The type of the column.
  duckdb::string key_name{};       // The name of the column in plans.
  KeyRange key_range;              // The smallest and the largest value of the column.
};

//______________________________________________________________________________________
// Return whether a bitmap or a Bloom filter of `build_count` keys is worth its costs for the scan of `target`. The
// rules and the numbers are the ones of `JoinFilterPushdownInfo::CanUseBloomFilter` in DuckDB 2.0.1, which is private.
bool is_key_filter_worthwhile(const duckdb::PhysicalComparisonJoin& join,
                              const duckdb::JoinFilterPushdownFilter& target, std::size_t build_count) {
  constexpr double kLargestBuildToProbeRatio = 1.0;
  constexpr double kLargestUnfilteredRatio = 0.1;
  constexpr std::size_t kLargestUnfilteredBuildCount = 4'194'304;
  const bool build_side_has_filter = join.filter_pushdown->build_side_has_filter;
  duckdb::idx_t probe_count = join.children[0].get().estimated_cardinality;
  if (build_side_has_filter) {
    probe_count = std::max(probe_count, target.estimated_scan_cardinality);
  }
  const double build_to_probe_ratio = static_cast<double>(build_count) / static_cast<double>(probe_count);
  if (build_to_probe_ratio > kLargestBuildToProbeRatio) {
    return false;
  }
  return build_side_has_filter || build_to_probe_ratio <= kLargestUnfilteredRatio ||
         build_count <= kLargestUnfilteredBuildCount;
}

//______________________________________________________________________________________
// Return whether a scan can compute the join key of type `key_type` for a filter on `column`.
bool can_filter_column(const duckdb::JoinFilterPushdownColumn& column, const duckdb::LogicalType& key_type) {
  return column.mode == duckdb::JoinFilterPushdownMode::RECONSTRUCT_EXPRESSION &&
         duckdb::RuntimeFilterCastUtil::GetRuntimeFilterInputType(column, key_type) == key_type;
}

//______________________________________________________________________________________
// Let the workers of `team` call `on_keys(keys)` for vectors of the type of `column` that hold the values of `column`
// of all keys of `build_keys`.
template <typename Tuple, typename OnKeys>
void visit_key_vectors(BuildKeys<Tuple> build_keys, const FilterColumn& column, WorkerTeam& team, OnKeys on_keys) {
  team.run_jobs(build_keys.tuple_ranges.size(), [&](std::size_t /*worker_index*/, std::size_t range_index) {
    duckdb::Vector keys{column.key_type};
    std::span<const Tuple> remaining_tuples = build_keys.tuple_ranges[range_index];
    while (!remaining_tuples.empty()) {
      const std::span<const Tuple> tuples =
          remaining_tuples.first(std::min(remaining_tuples.size(), std::size_t{STANDARD_VECTOR_SIZE}));
      remaining_tuples = remaining_tuples.subspan(tuples.size());
      call_with_key_type(column.key_type.InternalType(), [&]<typename T>() {
        const std::span<T> values{duckdb::FlatVector::GetDataMutable<T>(keys), tuples.size()};
        // The conversion undoes the one from the column to `JoinKey`.
        std::ranges::transform(tuples, values.begin(), [part = column.part](const Tuple& tuple) {
          return static_cast<T>(part.unpack(tuple.key.bits));
        });
      });
      duckdb::FlatVector::SetSize(keys, tuples.size());
      on_keys(keys);
    }
  });
}

//______________________________________________________________________________________
// Return the number of bits of a bitmap over `key_range`, one per possible key, or nothing if a Bloom filter of
// `build_count` keys is the better choice. The rule is the one of `JoinFilterPushdownInfo::FinalizeFilters`.
std::optional<duckdb::idx_t> choose_bitmap_size(const KeyRange& key_range, const duckdb::LogicalType& key_type,
                                                std::size_t build_count) {
  constexpr duckdb::idx_t kSmallBitmapBits = duckdb::idx_t{1} << 26U;
  duckdb::uhugeint_t span{};
  if (!duckdb::PrefixRangeFilter::SupportedType(key_type) ||
      !duckdb::PrefixRangeFilter::TryComputeSpan(key_range.smallest_key, key_range.largest_key, span)) {
    return std::nullopt;
  }
  if (span < duckdb::uhugeint_t{kSmallBitmapBits}) {
    return kSmallBitmapBits;
  }
  const duckdb::idx_t bloom_filter_bits = duckdb::BloomFilter::GetNumberOfSectors(build_count) * 64;
  return span <= duckdb::uhugeint_t{bloom_filter_bits} ? std::optional{bloom_filter_bits} : std::nullopt;
}

//______________________________________________________________________________________
// Return the number by which DuckDB's filters name condition `condition_index`, or nothing if they leave it out.
std::optional<duckdb::idx_t> find_filter_index(const duckdb::JoinFilterPushdownInfo& pushdown,
                                               duckdb::idx_t condition_index) {
  for (const duckdb::idx_t filter_index : std::views::iota(duckdb::idx_t{0}, pushdown.join_condition.size())) {
    if (pushdown.join_condition[filter_index] == condition_index) {
      return filter_index;
    }
  }
  return std::nullopt;
}

//______________________________________________________________________________________
// Return whether a scan of the probe side of `join` would take a bitmap or a Bloom filter of `column`.
bool has_filter_target(const duckdb::PhysicalComparisonJoin& join, const FilterColumn& column,
                       std::size_t build_count) {
  return std::ranges::any_of(join.filter_pushdown->probe_info, [&](const auto& target) {
    return is_key_filter_worthwhile(join, target, build_count) &&
           std::ranges::any_of(target.columns, [&](const duckdb::JoinFilterPushdownColumn& scan_column) {
             return scan_column.join_filter_idx == column.filter_index &&
                    can_filter_column(scan_column, column.key_type);
           });
  });
}

//______________________________________________________________________________________
// Return whether the values of `column` in `build_keys` are so large a share of its range that a filter of them would
// let more rows pass than the share for which DuckDB's scan turns a filter off. The workers of `team` count the values.
template <typename Tuple>
bool is_mostly_present(BuildKeys<Tuple> build_keys, const FilterColumn& column, WorkerTeam& team) {
  duckdb::uhugeint_t span{};
  if (!duckdb::PrefixRangeFilter::TryComputeSpan(column.key_range.smallest_key, column.key_range.largest_key, span)) {
    return false;
  }
  float threshold = 0;
  duckdb::idx_t vector_count = 0;
  duckdb::GetThresholdAndVectorsToCheck(duckdb::SelectivityOptionalFilterType::PRF, threshold, vector_count);
  // There are at most as many different values as tuples, so most columns need no count.
  const double possible_values = static_cast<double>(span.lower) + 1;
  const double largest_useful_count = static_cast<double>(threshold) * possible_values;
  if (span.upper != 0 || static_cast<double>(build_keys.tuple_count) <= largest_useful_count) {
    return false;
  }
  std::uint64_t smallest_value = 0;
  call_with_key_type(column.key_type.InternalType(), [&]<typename T>() {
    // NOLINTNEXTLINE(bugprone-signed-char-misuse): negative numbers keep their sign bits, as in a `JoinKey`.
    smallest_value = static_cast<std::uint64_t>(column.key_range.smallest_key.template GetValueUnsafe<T>());
  });
  ConcurrentBitmap present_values{span.lower + 1};
  team.run_jobs(build_keys.tuple_ranges.size(), [&](std::size_t /*worker_index*/, std::size_t range_index) {
    call_with_key_type(column.key_type.InternalType(), [&]<typename T>() {
      for (const Tuple& tuple : build_keys.tuple_ranges[range_index]) {
        // NOLINTNEXTLINE(bugprone-signed-char-misuse): negative numbers keep their sign bits, as in a `JoinKey`.
        const auto value = static_cast<std::uint64_t>(static_cast<T>(column.part.unpack(tuple.key.bits)));
        assert(value - smallest_value <= span.lower && "A build value is outside of the range of its column.");
        present_values.add(value - smallest_value);
      }
    });
  });
  const std::span<const std::uint64_t> words = present_values.get_words();
  const std::size_t present_count =
      std::transform_reduce(words.begin(), words.end(), std::size_t{0}, std::plus{},
                            [](std::uint64_t word) { return static_cast<std::size_t>(std::popcount(word)); });
  return static_cast<double>(present_count) > largest_useful_count;
}

//______________________________________________________________________________________
// Send a filter of `key_column` to every scan that a bitmap or a Bloom filter helps.
// `make_filter(input, threshold, vector_count)` returns the filter as an expression over the key expression `input`;
// the scan stops using the filter if more than the share `threshold` of the rows pass in `vector_count` vectors.
template <typename MakeFilter>
void send_key_filter(duckdb::ClientContext& context, const duckdb::PhysicalComparisonJoin& join,
                     const FilterColumn& key_column, std::size_t build_count,
                     duckdb::SelectivityOptionalFilterType filter_type, MakeFilter make_filter) {
  float threshold = 0;
  duckdb::idx_t vector_count = 0;
  duckdb::GetThresholdAndVectorsToCheck(filter_type, threshold, vector_count);
  for (const duckdb::JoinFilterPushdownFilter& target : join.filter_pushdown->probe_info) {
    if (!is_key_filter_worthwhile(join, target, build_count)) {
      continue;
    }
    for (const duckdb::JoinFilterPushdownColumn& column : target.columns) {
      if (column.join_filter_idx != key_column.filter_index || !can_filter_column(column, key_column.key_type)) {
        continue;
      }
      bool preserves_cast_errors = false;
      auto input =
          duckdb::RuntimeFilterCastUtil::CreateRuntimeFilterInputExpression(context, column, preserves_cast_errors);
      auto filter = duckdb::CreateSelectivityOptionalFilterExpression(
          make_filter(std::move(input), !preserves_cast_errors, threshold, vector_count), column.storage_type,
          threshold, vector_count);
      target.dynamic_filters->PushFilter(join, column.probe_column_index.column_index,
                                         duckdb::make_uniq<duckdb::ExpressionFilter>(std::move(filter)));
    }
  }
}

//______________________________________________________________________________________
// Return the function call `function(input)` with the bound data `data`.
duckdb::unique_ptr<duckdb::Expression> make_filter_call(const duckdb::ScalarFunction& function,
                                                        duckdb::unique_ptr<duckdb::Expression> input,
                                                        duckdb::unique_ptr<duckdb::FunctionData> data) {
  duckdb::vector<duckdb::unique_ptr<duckdb::Expression>> arguments{};
  arguments.push_back(std::move(input));
  return duckdb::make_uniq<duckdb::BoundFunctionExpression>(duckdb::BoundScalarFunction(function), std::move(arguments),
                                                            std::move(data));
}

//______________________________________________________________________________________
// Send a bitmap or a Bloom filter of the values of `column` in `build_keys` to the scans, and return the bitmap, or
// null if a Bloom filter was made. The type is a nullable pointer because DuckDB hands out the bitmap this way.
template <typename Tuple>
duckdb::unique_ptr<duckdb::PrefixRangeFilter> push_column_filter(duckdb::ClientContext& context,
                                                                 const duckdb::PhysicalComparisonJoin& join,
                                                                 BuildKeys<Tuple> build_keys,
                                                                 const FilterColumn& column, WorkerTeam& team) {
  const duckdb::LogicalType& key_type = column.key_type;
  const KeyRange& key_range = column.key_range;
  const std::size_t build_count = build_keys.tuple_count;
  if (const auto bit_count = choose_bitmap_size(key_range, key_type, build_count); bit_count.has_value()) {
    auto bitmap = duckdb::PrefixRangeFilter::CreatePrefixRangeFilter(key_type);
    bitmap->Initialize(context, build_count, key_range.smallest_key, key_range.largest_key, *bit_count);
    const auto build_state = bitmap->InitializeBuildState(context);
    visit_key_vectors(build_keys, column, team,
                      [&](duckdb::Vector& keys) { bitmap->InsertKeysParallel(keys, *build_state); });
    bitmap->MergeBuildState(*build_state);
    // GCC 14 stops with an internal error if the lambda below calls `bitmap.get()` itself.
    const duckdb::optional_ptr<duckdb::PrefixRangeFilter> scan_bitmap{bitmap.get()};
    send_key_filter(context, join, column, build_count, duckdb::SelectivityOptionalFilterType::PRF,
                    [&](auto input, bool drops_nulls, float threshold, duckdb::idx_t vector_count) {
                      return make_filter_call(
                          duckdb::PrefixRangeScalarFun::GetFunction(key_type), std::move(input),
                          duckdb::make_uniq<duckdb::PrefixRangeFunctionData>(scan_bitmap, drops_nulls, column.key_name,
                                                                             key_type, threshold, vector_count));
                    });
    return bitmap;
  }

  const auto bloom_filter = duckdb::make_shared_ptr<duckdb::BloomFilter>();
  bloom_filter->Initialize(context, build_count);
  visit_key_vectors(build_keys, column, team, [&](duckdb::Vector& keys) {
    // The scan computes the same hash function for its rows.
    duckdb::Vector hashes{duckdb::LogicalType::HASH};
    duckdb::VectorOperations::Hash(keys, hashes);
    bloom_filter->InsertHashes(hashes);
  });
  bloom_filter->Seal(context);
  if (bloom_filter->IsUseful()) {
    send_key_filter(context, join, column, build_count, duckdb::SelectivityOptionalFilterType::BF,
                    [&](auto input, bool drops_nulls, float threshold, duckdb::idx_t vector_count) {
                      return make_filter_call(
                          duckdb::BloomFilterScalarFun::GetFunction(key_type), std::move(input),
                          duckdb::make_uniq<duckdb::BloomFilterFunctionData>(bloom_filter, drops_nulls, column.key_name,
                                                                             key_type, threshold, vector_count));
                    });
  }
  return nullptr;
}

}  // namespace

//______________________________________________________________________________________________________________________
template <typename Tuple>
std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> push_scan_filters(
    duckdb::ClientContext& context, const duckdb::PhysicalComparisonJoin& join,
    duckdb::JoinFilterGlobalState& filter_state, BuildKeys<Tuple> build_keys, WorkerTeam& team) {
  assert(join.filter_pushdown != nullptr && "The join has no scan that could use a filter.");
  assert(build_keys.tuple_count > 0 && "An empty build side has no key range.");
  assert(!build_keys.key_parts.empty() && build_keys.key_parts.size() <= join.conditions.size() &&
         "Every key column belongs to a condition.");
  const bool has_several_columns = build_keys.key_parts.size() > 1;
  assert((!has_several_columns || std::ranges::all_of(join.conditions,
                                                      [](const duckdb::JoinCondition& condition) {
                                                        return condition.GetComparisonType() ==
                                                               duckdb::ExpressionType::COMPARE_EQUAL;
                                                      })) &&
         "Several key columns are compared with `=`.");
  auto smallest_and_largest = join.filter_pushdown->FinalizeMinMax(filter_state);
  // The chunk holds the smallest and the largest key of filter `f` in the columns `2 * f` and `2 * f + 1`.
  std::vector<FilterColumn> columns{};
  for (const std::size_t condition_index : std::views::iota(std::size_t{0}, build_keys.key_parts.size())) {
    const auto filter_index = find_filter_index(*join.filter_pushdown, condition_index);
    if (!filter_index.has_value()) {
      continue;
    }
    columns.push_back(FilterColumn{
        .filter_index = *filter_index,
        .part = build_keys.key_parts[condition_index],
        .key_type = join.conditions[condition_index].GetRHS().GetReturnType(),
        .key_name = join.conditions[condition_index].GetRHS().ToString(),
        .key_range = KeyRange{.smallest_key = smallest_and_largest->data[2 * *filter_index].GetValue(0),
                              .largest_key = smallest_and_largest->data[(2 * *filter_index) + 1].GetValue(0)}});
  }
  // Without DuckDB's hash table, this function sends only the ranges of the keys.
  join.filter_pushdown->FinalizeFilters(context, join, std::move(smallest_and_largest));

  std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> bitmaps{};
  for (const FilterColumn& column : columns) {
    // The range of a single value already is an exact filter.
    if (duckdb::Value::NotDistinctFrom(column.key_range.smallest_key, column.key_range.largest_key) ||
        !has_filter_target(join, column, build_keys.tuple_count) ||
        (has_several_columns && is_mostly_present(build_keys, column, team))) {
      continue;
    }
    auto bitmap = push_column_filter(context, join, build_keys, column, team);
    if (bitmap != nullptr) {
      bitmaps.push_back(std::move(bitmap));
    }
  }
  return bitmaps;
}

// The function is compiled here for the two kinds of build tuples.
template std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> push_scan_filters(
    duckdb::ClientContext&, const duckdb::PhysicalComparisonJoin&, duckdb::JoinFilterGlobalState&,
    BuildKeys<NarrowTuple>, WorkerTeam&);
template std::vector<duckdb::unique_ptr<duckdb::PrefixRangeFilter>> push_scan_filters(
    duckdb::ClientContext&, const duckdb::PhysicalComparisonJoin&, duckdb::JoinFilterGlobalState&, BuildKeys<WideTuple>,
    WorkerTeam&);

}  // namespace dse
