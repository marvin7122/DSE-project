#include "worker_team.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <atomic>     // std::atomic
#include <cstddef>    // std::size_t
#include <ranges>     // std::views::iota
#include <stdexcept>  // std::runtime_error
#include <vector>     // std::vector

namespace {

using dse::WorkerTeam;
using ::testing::Each;

//______________________________________________________________________________________
// Throw on worker 2 only, so that a test can observe a failing helper thread.
void fail_on_worker_two(std::size_t worker_index) {
  if (worker_index == 2) {
    throw std::runtime_error{"worker 2 failed on purpose"};
  }
}

//______________________________________________________________________________________
// Intent: every worker runs every step exactly once, over many steps in a row.
TEST(WorkerTeam, runsEveryStepOnceOnEveryWorker) {
  constexpr std::size_t kStepCount = 200;
  WorkerTeam team{4};
  std::vector<std::size_t> calls_per_worker(team.get_worker_count());
  for ([[maybe_unused]] const std::size_t step : std::views::iota(std::size_t{0}, kStepCount)) {
    team.run_on_every_worker([&calls_per_worker](std::size_t worker_index) { ++calls_per_worker.at(worker_index); });
  }
  EXPECT_EQ(calls_per_worker.size(), 4);
  EXPECT_THAT(calls_per_worker, Each(kStepCount));
}

//______________________________________________________________________________________
// Intent: every job runs exactly once, whichever worker takes it.
TEST(WorkerTeam, runsEveryJobOnce) {
  WorkerTeam team{4};
  std::vector<std::size_t> calls_per_job(1000);
  team.run_jobs(calls_per_job.size(), [&calls_per_job](std::size_t /*worker_index*/, std::size_t job_index) {
    ++calls_per_job.at(job_index);
  });
  EXPECT_THAT(calls_per_job, Each(1));
}

//______________________________________________________________________________________
// Intent: a team without workers would never finish a step, so a request for 0 workers yields the calling thread.
TEST(WorkerTeam, hasAtLeastOneWorker) {
  WorkerTeam team{0};
  EXPECT_EQ(team.get_worker_count(), 1);
}

//______________________________________________________________________________________
// Intent: an exception on a helper thread reaches the caller, and the team still works afterward.
TEST(WorkerTeam, rethrowsFailureAndStaysUsable) {
  WorkerTeam team{3};
  EXPECT_THROW(team.run_on_every_worker(fail_on_worker_two), std::runtime_error);

  std::atomic<std::size_t> call_count{0};
  team.run_on_every_worker([&call_count](std::size_t /*worker_index*/) { ++call_count; });
  EXPECT_EQ(call_count.load(), 3);
}

}  // namespace
