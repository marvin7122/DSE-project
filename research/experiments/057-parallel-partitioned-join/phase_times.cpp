// Split the time of `dse::parallel_partitioned_hash_join` into its phases (experiment 057, diagnosis): writing to fresh
// memory of the size of the probe side, partitioning (which contains such writes), and joining the ordered probe side.
// Usage: phase_times <build key file> <probe key file>. Output: nanoseconds per probe tuple, medians of 5 repetitions.

#include <algorithm>  // std::ranges::fill, std::ranges::sort, std::min
#include <array>      // std::array
#include <chrono>     // std::chrono::steady_clock
#include <cstddef>    // std::size_t
#include <iostream>   // std::cout
#include <span>       // std::span
#include <vector>     // std::vector

#include "hash_join.h"              // dse::parallel_hash_join
#include "key_trace.h"              // dse::load_key_column, dse::build_tuples_from_keys
#include "partitioned_hash_join.h"  // dse::partition_probe_tuples_in_parallel
#include "unchained_hash_table.h"   // dse::UnchainedHashTable

//______________________________________________________________________________________
// Return the median time of `step()` in nanoseconds.
template <typename Step>
double measure(Step step) {
  std::array<double, 5> times{};
  for (double& time : times) {
    const auto start_time = std::chrono::steady_clock::now();
    step();
    time = std::chrono::duration<double, std::nano>{std::chrono::steady_clock::now() - start_time}.count();
  }
  std::ranges::sort(times);
  return times[2];
}

//______________________________________________________________________________________
// Print one row per worker count.
int main(int, char* argv[]) {
  const auto build_tuples = dse::build_tuples_from_keys(dse::load_key_column(argv[1]).value());
  std::vector<dse::ProbeTuple> probe_tuples{};
  // The keys have a name, because GCC 14 destroys a temporary in the range of a loop before the first iteration.
  const std::vector<dse::JoinKey> probe_keys = dse::load_key_column(argv[2]).value();
  for (const dse::JoinKey key : probe_keys) {
    probe_tuples.push_back({.key = key, .payload = dse::Payload{probe_tuples.size()}});
  }
  const dse::UnchainedHashTable table{std::span<const dse::BuildTuple>{build_tuples}};
  const auto partition_count = dse::PartitionCount::round_up(1024);
  const auto probe_count = static_cast<double>(probe_tuples.size());
  const auto ordered_tuples = dse::partition_probe_tuples(probe_tuples, partition_count);
  std::cout << "workers,fresh_memory,partition,join_ordered,join_plain\n";
  for (const std::size_t worker_count : {1, 4, 8, 16, 32}) {
    dse::WorkerTeam team{worker_count};
    const double fresh_time = measure([&] {
      dse::UninitializedArray<dse::ProbeTuple> fresh_tuples{probe_tuples.size()};
      const std::size_t part_size = (probe_tuples.size() + worker_count - 1) / worker_count;
      team.run_on_every_worker([&](std::size_t worker_index) {
        const std::size_t first_index = std::min(worker_index * part_size, probe_tuples.size());
        std::ranges::fill(
            fresh_tuples.get_elements().subspan(first_index, std::min(part_size, probe_tuples.size() - first_index)),
            dse::ProbeTuple{});
      });
    });
    const double partition_time =
        measure([&] { (void)dse::partition_probe_tuples_in_parallel(probe_tuples, partition_count, team); });
    const double ordered_time =
        measure([&] { (void)dse::parallel_hash_join(table, ordered_tuples.get_elements(), team); });
    const double plain_time = measure([&] { (void)dse::parallel_hash_join(table, probe_tuples, team); });
    std::cout << worker_count << ',' << fresh_time / probe_count << ',' << partition_time / probe_count << ','
              << ordered_time / probe_count << ',' << plain_time / probe_count << std::endl;
  }
}
