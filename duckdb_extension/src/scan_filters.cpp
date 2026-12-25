#include "scan_filters.h"

#include <algorithm>  // std::max, std::min, std::ranges::any_of, std::ranges::transform
#include <cassert>    // assert
#include <cstddef>    // std::size_t
#include <optional>   // std::optional
#include <ranges>     // std::views::iota
#include <utility>    // std::move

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
// Let the workers of `team` call `on_keys(keys)` for vectors of type `key_type` that hold all keys of `build_keys`.
template <typename Tuple, typename OnKeys>
void visit_key_vectors(BuildKeys<Tuple> build_keys, const duckdb::LogicalType& key_type, WorkerTeam& team,
                       OnKeys on_keys) {
  team.run_jobs(build_keys.tuple_blocks.size(), [&](std::size_t /*worker_index*/, std::size_t block_index) {
    duckdb::Vector keys{key_type};
    std::span<const Tuple> remaining_tuples = build_keys.tuple_blocks[block_index];
    while (!remaining_tuples.empty()) {
      const std::span<const Tuple> tuples =
          remaining_tuples.first(std::min(remaining_tuples.size(), std::size_t{STANDARD_VECTOR_SIZE}));
      remaining_tuples = remaining_tuples.subspan(tuples.size());
      call_with_key_type(key_type.InternalType(), [&]<typename T>() {
        const std::span<T> values{duckdb::FlatVector::GetDataMutable<T>(keys), tuples.size()};
        // The conversion undoes the one from the column to `JoinKey`.
        std::ranges::transform(tuples, values.begin(),
                               [](const Tuple& tuple) { return static_cast<T>(tuple.key.bits); });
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
// Send a filter to every scan that a bitmap or a Bloom filter helps. `make_filter(input, threshold, vector_count)`
// returns the filter as an expression over the key expression `input`; the scan stops using the filter if more than the
// share `threshold` of the rows pass in `vector_count` vectors.
template <typename MakeFilter>
void send_key_filter(duckdb::ClientContext& context, const duckdb::PhysicalComparisonJoin& join,
                     const duckdb::LogicalType& key_type, std::size_t build_count,
                     duckdb::SelectivityOptionalFilterType filter_type, MakeFilter make_filter) {
  float threshold = 0;
  duckdb::idx_t vector_count = 0;
  duckdb::GetThresholdAndVectorsToCheck(filter_type, threshold, vector_count);
  for (const duckdb::JoinFilterPushdownFilter& target : join.filter_pushdown->probe_info) {
    if (!is_key_filter_worthwhile(join, target, build_count)) {
      continue;
    }
    for (const duckdb::JoinFilterPushdownColumn& column : target.columns) {
      if (!can_filter_column(column, key_type)) {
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

}  // namespace

//______________________________________________________________________________________________________________________
template <typename Tuple>
duckdb::unique_ptr<duckdb::PrefixRangeFilter> push_scan_filters(duckdb::ClientContext& context,
                                                                const duckdb::PhysicalComparisonJoin& join,
                                                                duckdb::JoinFilterGlobalState& filter_state,
                                                                BuildKeys<Tuple> build_keys, WorkerTeam& team) {
  assert(join.filter_pushdown != nullptr && "The join has no scan that could use a filter.");
  assert(build_keys.tuple_count > 0 && "An empty build side has no key range.");
  auto smallest_and_largest = join.filter_pushdown->FinalizeMinMax(filter_state);
  const KeyRange key_range{.smallest_key = smallest_and_largest->data[0].GetValue(0),
                           .largest_key = smallest_and_largest->data[1].GetValue(0)};
  // Without DuckDB's hash table, this function sends only the range of the keys.
  join.filter_pushdown->FinalizeFilters(context, join, std::move(smallest_and_largest));

  // The filters below need the values of the only key column; a tuple with several key columns holds them packed.
  const auto is_equality = [](const duckdb::JoinCondition& condition) {
    return condition.GetComparisonType() == duckdb::ExpressionType::COMPARE_EQUAL;
  };
  if (std::ranges::count_if(join.conditions, is_equality) > 1) {
    return nullptr;
  }
  const std::size_t build_count = build_keys.tuple_count;
  const bool is_worthwhile = std::ranges::any_of(join.filter_pushdown->probe_info, [&](const auto& target) {
    return is_key_filter_worthwhile(join, target, build_count);
  });
  // The range of a single key already is an exact filter.
  if (!is_worthwhile || duckdb::Value::NotDistinctFrom(key_range.smallest_key, key_range.largest_key)) {
    return nullptr;
  }

  const duckdb::LogicalType key_type = join.conditions[0].GetRHS().GetReturnType();
  const duckdb::string key_name = join.conditions[0].GetRHS().ToString();
  if (const auto bit_count = choose_bitmap_size(key_range, key_type, build_count); bit_count.has_value()) {
    auto bitmap = duckdb::PrefixRangeFilter::CreatePrefixRangeFilter(key_type);
    bitmap->Initialize(context, build_count, key_range.smallest_key, key_range.largest_key, *bit_count);
    const auto build_state = bitmap->InitializeBuildState(context);
    visit_key_vectors(build_keys, key_type, team,
                      [&](duckdb::Vector& keys) { bitmap->InsertKeysParallel(keys, *build_state); });
    bitmap->MergeBuildState(*build_state);
    send_key_filter(context, join, key_type, build_count, duckdb::SelectivityOptionalFilterType::PRF,
                    [&](auto input, bool drops_nulls, float threshold, duckdb::idx_t vector_count) {
                      return make_filter_call(
                          duckdb::PrefixRangeScalarFun::GetFunction(key_type), std::move(input),
                          duckdb::make_uniq<duckdb::PrefixRangeFunctionData>(bitmap.get(), drops_nulls, key_name,
                                                                             key_type, threshold, vector_count));
                    });
    return bitmap;
  }

  const auto bloom_filter = duckdb::make_shared_ptr<duckdb::BloomFilter>();
  bloom_filter->Initialize(context, build_count);
  visit_key_vectors(build_keys, key_type, team, [&](duckdb::Vector& keys) {
    // The scan computes the same hash function for its rows.
    duckdb::Vector hashes{duckdb::LogicalType::HASH};
    duckdb::VectorOperations::Hash(keys, hashes);
    bloom_filter->InsertHashes(hashes);
  });
  bloom_filter->Seal(context);
  if (bloom_filter->IsUseful()) {
    send_key_filter(context, join, key_type, build_count, duckdb::SelectivityOptionalFilterType::BF,
                    [&](auto input, bool drops_nulls, float threshold, duckdb::idx_t vector_count) {
                      return make_filter_call(
                          duckdb::BloomFilterScalarFun::GetFunction(key_type), std::move(input),
                          duckdb::make_uniq<duckdb::BloomFilterFunctionData>(bloom_filter, drops_nulls, key_name,
                                                                             key_type, threshold, vector_count));
                    });
  }
  return nullptr;
}

// The function is compiled here for the two kinds of build tuples.
template duckdb::unique_ptr<duckdb::PrefixRangeFilter> push_scan_filters(duckdb::ClientContext&,
                                                                         const duckdb::PhysicalComparisonJoin&,
                                                                         duckdb::JoinFilterGlobalState&,
                                                                         BuildKeys<NarrowTuple>, WorkerTeam&);
template duckdb::unique_ptr<duckdb::PrefixRangeFilter> push_scan_filters(duckdb::ClientContext&,
                                                                         const duckdb::PhysicalComparisonJoin&,
                                                                         duckdb::JoinFilterGlobalState&,
                                                                         BuildKeys<WideTuple>, WorkerTeam&);

}  // namespace dse
