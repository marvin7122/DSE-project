#include "build_team.h"

#include <algorithm>   // std::max, std::min
#include <filesystem>  // std::filesystem::path
#include <format>      // std::format
#include <fstream>     // std::ifstream
#include <ranges>      // std::views::iota
#include <set>         // std::set
#include <string>      // std::getline, std::string
#include <thread>      // std::thread::hardware_concurrency

#include "duckdb/parallel/task_scheduler.hpp"  // duckdb::TaskScheduler

namespace dse {

namespace {

//______________________________________________________________________________________
// Return the number of processor cores, or the number of hardware threads if Linux does not name the cores.
std::size_t count_cores() {
  const std::size_t hardware_thread_count = std::max(std::thread::hardware_concurrency(), 1U);
  // Hardware threads of the same core have the same list, for example "0,16".
  std::set<std::string> thread_lists{};
  for (const std::size_t thread_index : std::views::iota(std::size_t{0}, hardware_thread_count)) {
    std::ifstream list_file{
        std::filesystem::path{std::format("/sys/devices/system/cpu/cpu{}/topology/core_cpus_list", thread_index)}};
    std::string thread_list{};
    if (!std::getline(list_file, thread_list)) {
      return hardware_thread_count;
    }
    thread_lists.insert(thread_list);
  }
  return thread_lists.size();
}

}  // namespace

//______________________________________________________________________________________________________________________
WorkerTeam make_build_team(duckdb::ClientContext& context, std::size_t row_count) {
  // For a small build side, starting the threads takes longer than the work.
  constexpr std::size_t kLeastParallelRowCount = 100'000;
  if (row_count < kLeastParallelRowCount) {
    return WorkerTeam{1};
  }
  // Optimization E088: the build is limited by the memory, so a second thread per core only slows the first one down.
  // Evidence: research/experiments/088-build-threads-per-core/.
  static const std::size_t core_count = count_cores();
  const auto thread_count = static_cast<std::size_t>(duckdb::TaskScheduler::GetScheduler(context).NumberOfThreads());
  return WorkerTeam{std::min(thread_count, core_count)};
}

}  // namespace dse
