#ifndef DSE_WORKER_TEAM_H
#define DSE_WORKER_TEAM_H

#include <barrier>     // std::barrier
#include <cstddef>     // std::size_t
#include <exception>   // std::exception_ptr
#include <functional>  // std::function
#include <thread>      // std::jthread
#include <utility>     // std::move
#include <vector>      // std::vector

namespace dse {

// Represents a fixed team of workers that runs one parallel step after another. The calling thread is worker 0.
//
// The threads live as long as the team: starting a thread takes tens of microseconds, and a parallel build of the
// paper's table takes about a millisecond, so new threads for every step would distort the measurement.
//
// Requires: only the thread that constructed the team calls its member functions, and never from within a task.
class WorkerTeam {
 public:
  // Represents one parallel step; every worker calls it with its own worker index.
  using WorkerTask = std::function<void(std::size_t)>;

 private:
  // `task_`, `is_stopping_` and `failures_` are plain members without a data race: the calling thread writes the first
  // two only before it arrives at `start_barrier_`, the workers access all three only between the two barriers, and the
  // calling thread reads `failures_` only after `finish_barrier_`.
  WorkerTask task_{};                           // The current step.
  bool is_stopping_{false};                     // Whether the helper threads return instead of running `task_`.
  std::vector<std::exception_ptr> failures_;    // `failures_[w]` = what worker `w` threw in this step; null if nothing.
  std::barrier<> start_barrier_;                // Releases all workers into a step.
  std::barrier<> finish_barrier_;               // Releases the calling thread once every worker has finished the step.
  std::vector<std::jthread> helper_threads_{};  // Workers 1, 2, ...; declared last, so that they are joined first.

  //______________________________________________________________________________________
  // Run `task_` as worker `worker_index` and keep an exception for the calling thread.
  void run_current_task(std::size_t worker_index);

  //______________________________________________________________________________________
  // Run one step after another as worker `worker_index` until the team stops.
  void serve_steps(std::size_t worker_index);

  //______________________________________________________________________________________
  // Make every helper thread that was started return, also if the constructor could not start all of them.
  void stop_helper_threads();

  //______________________________________________________________________________________
  // Run `task` on all workers, wait for all of them, and rethrow the first exception by worker index.
  void run_step(WorkerTask task);

  //______________________________________________________________________________________
  // Return the number of workers.
  [[nodiscard]] std::size_t count_workers() const { return failures_.size(); }

 public:
  //______________________________________________________________________________________
  // Construct a team of `worker_count` workers, the calling thread included; 0 counts as 1.
  explicit WorkerTeam(std::size_t worker_count);

  ~WorkerTeam();  // DESTRUCTOR

  // The helper threads hold the address of the team, so the team stays where it is.
  WorkerTeam(const WorkerTeam&) = delete;             // COPY-CONSTRUCTOR
  WorkerTeam& operator=(const WorkerTeam&) = delete;  // COPY-ASSIGNMENT
  WorkerTeam(WorkerTeam&&) = delete;                  // MOVE-CONSTRUCTOR
  WorkerTeam& operator=(WorkerTeam&&) = delete;       // MOVE-ASSIGNMENT

  //______________________________________________________________________________________
  // Return the number of workers, at least 1.
  [[nodiscard]] std::size_t get_worker_count() const { return count_workers(); }

  //______________________________________________________________________________________
  // Call `task(worker_index)` once on every worker and return when all calls have returned.
  // If calls throw, the exception of the worker with the lowest index is rethrown.
  void run_on_every_worker(WorkerTask task) { run_step(std::move(task)); }

  //______________________________________________________________________________________
  // Call `job(worker_index, job_index)` once for every job index below `job_count` and return when all calls have
  // returned. A worker takes the next job when it is done with one, so that a slow worker does not hold up the rest.
  // If calls throw, one of the exceptions is rethrown, and some jobs may not have run.
  void run_jobs(std::size_t job_count, const std::function<void(std::size_t, std::size_t)>& job);
};

}  // namespace dse

#endif  // DSE_WORKER_TEAM_H
