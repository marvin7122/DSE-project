// Compare the parallel hash join with and without a probe side ordered by hash partition (experiment 057) on the keys
// of real join columns, for all three tables and 1 to 32 workers. The files are the traces of
// `tools/dump_tpch_keys.sql`.
//
// Output: one CSV row per table and worker count, with the median time of one join divided by the number of probe
// tuples. The time of the partitioned join contains the partitioning. Building the table and destroying the output are
// not measured. The program exits with 1 if a join returns a number of joined tuples other than the expected one.

#include <algorithm>     // std::ranges::sort
#include <array>         // std::array
#include <charconv>      // std::from_chars
#include <chrono>        // std::chrono::steady_clock
#include <cstddef>       // std::size_t
#include <exception>     // std::exception
#include <filesystem>    // std::filesystem::path
#include <iostream>      // std::cout, std::cerr, std::flush
#include <memory>        // std::to_address
#include <ranges>        // std::views::drop, std::ranges::to
#include <span>          // std::span
#include <stdexcept>     // std::runtime_error
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <system_error>  // std::errc
#include <utility>       // std::move
#include <vector>        // std::vector

#include "chained_hash_table.h"     // dse::ChainedHashTable
#include "hash_join.h"              // dse::parallel_hash_join
#include "join_tuple.h"             // dse::BuildTuple, dse::JoinedTuple, dse::JoinKey, dse::Payload, dse::ProbeTuple
#include "key_trace.h"              // dse::load_key_column, dse::build_tuples_from_keys
#include "partition_count.h"        // dse::PartitionCount
#include "partitioned_hash_join.h"  // dse::parallel_partitioned_hash_join
#include "robin_hood_hash_table.h"  // dse::RobinHoodHashTable
#include "unchained_hash_table.h"   // dse::UnchainedHashTable
#include "worker_team.h"            // dse::WorkerTeam

namespace {

using dse::BuildTuple;
using dse::JoinedTuple;
using dse::JoinKey;
using dse::ProbeTuple;
using dse::WorkerTeam;

//______________________________________________________________________________________
// Return the keys of the file `file_name`; throw if it cannot be read.
std::vector<JoinKey> load_keys(std::string_view file_name) {
  auto keys = dse::load_key_column(std::filesystem::path{file_name});
  if (!keys.has_value()) {
    throw std::runtime_error{"cannot load the key column " + std::string{file_name}};
  }
  return *std::move(keys);
}

//______________________________________________________________________________________
// Return the number that `text` holds; throw if it is not a decimal number.
std::size_t parse_count(std::string_view text) {
  std::size_t count = 0;
  // `std::from_chars` is the interface that forces raw pointers: it takes a character range `[begin, end)`.
  const char* const text_end = std::to_address(text.end());
  const auto [parse_end, error_code] = std::from_chars(std::to_address(text.begin()), text_end, count);
  if (error_code != std::errc{} || parse_end != text_end) {
    throw std::runtime_error{"the expected match count is not a number"};
  }
  return count;
}

//______________________________________________________________________________________
// Return one probe tuple per key of `probe_keys`, with the row number as payload.
std::vector<ProbeTuple> make_probe_tuples(std::span<const JoinKey> probe_keys) {
  std::vector<ProbeTuple> probe_tuples{};
  probe_tuples.reserve(probe_keys.size());
  for (const JoinKey probe_key : probe_keys) {
    probe_tuples.push_back(ProbeTuple{.key = probe_key, .payload = dse::Payload{probe_tuples.size()}});
  }
  return probe_tuples;
}

//______________________________________________________________________________________
// Return the median time of `join()` in nanoseconds; throw if it does not return `expected_tuple_count` joined tuples.
template <typename Join>
double measure_join(std::size_t expected_tuple_count, Join join) {
  constexpr std::size_t kRepetitionCount = 3;
  std::array<double, kRepetitionCount> join_nanoseconds{};
  for (double& nanoseconds : join_nanoseconds) {
    const auto start_time = std::chrono::steady_clock::now();
    const std::vector<std::vector<JoinedTuple>> joined_parts = join();
    nanoseconds = std::chrono::duration<double, std::nano>{std::chrono::steady_clock::now() - start_time}.count();
    std::size_t joined_tuple_count = 0;
    for (const std::vector<JoinedTuple>& joined_part : joined_parts) {
      joined_tuple_count += joined_part.size();
    }
    if (joined_tuple_count != expected_tuple_count) {
      throw std::runtime_error{"a join returned a wrong number of tuples"};
    }
  }
  std::ranges::sort(join_nanoseconds);
  return join_nanoseconds.at(kRepetitionCount / 2);
}

//______________________________________________________________________________________
// Print the rows of the `Table` named `table_name`.
template <typename Table>
void print_rows(std::string_view table_name, std::span<const BuildTuple> build_tuples,
                std::span<const ProbeTuple> probe_tuples, std::size_t expected_tuple_count) {
  constexpr std::array<std::size_t, 5> kWorkerCounts{1, 4, 8, 16, 32};
  const dse::PartitionCount partition_count = dse::PartitionCount::round_up(1024);
  const Table table{build_tuples};
  const auto probe_count = static_cast<double>(probe_tuples.size());
  for (const std::size_t worker_count : kWorkerCounts) {
    WorkerTeam team{worker_count};
    const double plain_time =
        measure_join(expected_tuple_count, [&] { return dse::parallel_hash_join(table, probe_tuples, team); });
    const double partitioned_time = measure_join(expected_tuple_count, [&] {
      return dse::parallel_partitioned_hash_join(table, probe_tuples, partition_count, team);
    });
    std::cout << table_name << ',' << build_tuples.size() << ',' << probe_tuples.size() << ',' << worker_count << ','
              << plain_time / probe_count << ',' << partitioned_time / probe_count << '\n'
              << std::flush;  // So that a long run shows its progress.
  }
}

}  // namespace

//______________________________________________________________________________________
// Print the measurements; return 1 if a file cannot be read or a join is wrong, and 2 if the command line is invalid.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string_view>>();
  if (arguments.size() != 3) {
    std::cerr << "usage: parallel_trace_join_bench <build key file> <probe key file> <expected match count>\n";
    return 2;
  }
  try {
    const std::vector<BuildTuple> build_tuples = dse::build_tuples_from_keys(load_keys(arguments[0]));
    const std::vector<ProbeTuple> probe_tuples = make_probe_tuples(load_keys(arguments[1]));
    const std::size_t expected_tuple_count = parse_count(arguments[2]);
    std::cout << "table,build_tuples,probe_tuples,workers,plain_ns_per_probe,partitioned_ns_per_probe\n";
    print_rows<dse::UnchainedHashTable>("unchained", build_tuples, probe_tuples, expected_tuple_count);
    print_rows<dse::ChainedHashTable>("chained", build_tuples, probe_tuples, expected_tuple_count);
    print_rows<dse::RobinHoodHashTable>("robin_hood", build_tuples, probe_tuples, expected_tuple_count);
  } catch (const std::exception& failure) {
    std::cerr << "error: " << failure.what() << '\n';
    return 1;
  }
  return 0;
}
