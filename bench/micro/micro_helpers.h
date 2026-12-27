#ifndef DSE_BENCH_MICRO_HELPERS_H
#define DSE_BENCH_MICRO_HELPERS_H

#include <benchmark/benchmark.h>

#include <cstddef>  // std::size_t

namespace dse::micro {

//______________________________________________________________________________________________________________________
// Report `items_per_iteration` processed items per iteration, so that Google Benchmark prints a rate per tuple or
// probe next to the time per iteration.
inline void report_items(benchmark::State& state, std::size_t items_per_iteration) {
  // Nothing to assert: every number of items is legal.
  state.SetItemsProcessed(state.iterations() * static_cast<benchmark::IterationCount>(items_per_iteration));
}

}  // namespace dse::micro

#endif  // DSE_BENCH_MICRO_HELPERS_H
