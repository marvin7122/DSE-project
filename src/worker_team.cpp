#include "worker_team.h"

#include <algorithm>  // std::max, std::ranges::fill, std::ranges::find_if
#include <atomic>     // std::atomic
#include <ranges>     // std::views::iota
#include <utility>    // std::move

namespace dse {

//______________________________________________________________________________________
void WorkerTeam::run_current_task(std::size_t worker_index) {
  try {
    task_(worker_index);
  } catch (...) {
    // An exception must not leave a helper thread, which would terminate the program.
    failures_.at(worker_index) = std::current_exception();
  }
}

//______________________________________________________________________________________
void WorkerTeam::serve_steps(std::size_t worker_index) {
  while (true) {
    start_barrier_.arrive_and_wait();
    if (is_stopping_) {
      return;
    }
    run_current_task(worker_index);
    finish_barrier_.arrive_and_wait();
  }
}

//______________________________________________________________________________________
void WorkerTeam::stop_helper_threads() {
  is_stopping_ = true;
  // The barrier opens once every worker has arrived. Arrive for the calling thread, and for every helper thread that
  // the constructor failed to start; otherwise the started ones would wait forever.
  const std::size_t missing_worker_count = count_workers() - helper_threads_.size();
  for ([[maybe_unused]] const std::size_t missing_worker : std::views::iota(std::size_t{0}, missing_worker_count)) {
    start_barrier_.arrive_and_drop();
  }
}

//______________________________________________________________________________________
void WorkerTeam::run_step(WorkerTask task) {
  std::ranges::fill(failures_, nullptr);
  task_ = std::move(task);

  start_barrier_.arrive_and_wait();
  run_current_task(0);
  finish_barrier_.arrive_and_wait();

  // The task may refer to locals of the caller, so it does not outlive the step.
  task_ = nullptr;
  const auto first_failure =
      std::ranges::find_if(failures_, [](const std::exception_ptr& failure) { return failure != nullptr; });
  if (first_failure != failures_.end()) {
    std::rethrow_exception(*first_failure);
  }
}

//______________________________________________________________________________________
WorkerTeam::WorkerTeam(std::size_t worker_count)
    : failures_(std::max(worker_count, std::size_t{1})),
      start_barrier_{static_cast<std::ptrdiff_t>(failures_.size())},
      finish_barrier_{static_cast<std::ptrdiff_t>(failures_.size())} {
  helper_threads_.reserve(failures_.size() - 1);
  try {
    for (const std::size_t worker_index : std::views::iota(std::size_t{1}, failures_.size())) {
      helper_threads_.emplace_back([this, worker_index] { serve_steps(worker_index); });
    }
  } catch (...) {
    stop_helper_threads();
    throw;
  }
}

//______________________________________________________________________________________
WorkerTeam::~WorkerTeam() { stop_helper_threads(); }  // DESTRUCTOR

//______________________________________________________________________________________
void WorkerTeam::run_jobs(std::size_t job_count, const std::function<void(std::size_t, std::size_t)>& job) {
  std::atomic<std::size_t> next_job_index{0};
  run_on_every_worker([&next_job_index, job_count, &job](std::size_t worker_index) {
    std::size_t job_index = next_job_index.fetch_add(1);
    while (job_index < job_count) {
      job(worker_index, job_index);
      job_index = next_job_index.fetch_add(1);
    }
  });
}

}  // namespace dse
