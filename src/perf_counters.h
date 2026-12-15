#ifndef DSE_PERF_COUNTERS_H
#define DSE_PERF_COUNTERS_H

#include <array>    // std::array
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint64_t

namespace dse {

// Represents the hardware event counts of one measured code section.
struct PerfCounterReading {
  std::uint64_t cycles{};              // CPU cycles while the section ran (`perf` event `cycles`).
  std::uint64_t instructions{};        // Retired instructions (`instructions`).
  std::uint64_t branch_misses{};       // Number of mispredicted branches (`branch-misses`).
  std::uint64_t last_level_misses{};   // Number last-level cache misses (`cache-misses`).
  std::uint64_t level1_data_misses{};  // Number of Level-1 data cache load misses (`L1-dcache-load-misses`).
};

// Represents a group of hardware performance counters for the calling thread, opened with `perf_event_open(2)`.
//
// Guarantee: when `has_counters()` is true, `stop()` returns the events counted in user space between the last
// `start()` and `stop()`; the group is scheduled as a whole, so all counts cover the same instructions. When the
// kernel refuses the counters (for example `/proc/sys/kernel/perf_event_paranoid` is 3, or in a virtual machine
// without a performance monitoring unit), `has_counters()` is false and `stop()` returns zeros, so that a benchmark
// still reports its timings.
class PerfCounterGroup {
 private:
  static constexpr std::size_t kEventCount = 5;  // The number of fields of `PerfCounterReading`.

  // `event_file_descriptors_[i]` = the descriptor of event `i` in `PerfCounterReading` order; `-1` = not open.
  // Descriptor 0 is the group leader, which starts, stops and reads the whole group.
  std::array<int, kEventCount> event_file_descriptors_{};

  //______________________________________________________________________________________
  // Return whether every event of the group is open.
  [[nodiscard]] bool are_all_events_open() const;

  //______________________________________________________________________________________
  // Close every open descriptor and mark every event as not open, so that a failed open leaves no descriptor behind.
  void close_all_events();

  //______________________________________________________________________________________
  // Reset all counters of the group to zero and start counting.
  // Requires: every event is open.
  void reset_and_enable_group();

  //______________________________________________________________________________________
  // Stop counting and return the counts of the group; zeros if the kernel delivers an incomplete group.
  // Requires: every event is open.
  [[nodiscard]] PerfCounterReading disable_and_read_group();

 public:
  //______________________________________________________________________________________
  // Open the five counters for the calling thread, stopped and set to zero.
  PerfCounterGroup();

  //______________________________________________________________________________________
  // Close the counters.
  ~PerfCounterGroup();  // DESTRUCTOR

  PerfCounterGroup(const PerfCounterGroup&) = delete;             // COPY-CONSTRUCTOR
  PerfCounterGroup& operator=(const PerfCounterGroup&) = delete;  // COPY-ASSIGNMENT
  PerfCounterGroup(PerfCounterGroup&&) = delete;                  // MOVE-CONSTRUCTOR
  PerfCounterGroup& operator=(PerfCounterGroup&&) = delete;       // MOVE-ASSIGNMENT

  //______________________________________________________________________________________
  // Return whether the kernel granted the counters.
  [[nodiscard]] bool has_counters() const;

  //______________________________________________________________________________________
  // Reset all counters to zero and start counting.
  void start();

  //______________________________________________________________________________________
  // Stop counting and return the counts since the last `start()`; zeros when `has_counters()` is false.
  [[nodiscard]] PerfCounterReading stop();
};

}  // namespace dse

#endif  // DSE_PERF_COUNTERS_H
