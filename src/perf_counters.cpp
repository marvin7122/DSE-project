#include "perf_counters.h"

#include <linux/perf_event.h>  // perf_event_attr, PERF_* constants
#include <sys/ioctl.h>         // ioctl
#include <sys/syscall.h>       // SYS_perf_event_open
#include <unistd.h>            // close, read, syscall

#include <algorithm>  // std::ranges::all_of, std::ranges::fill
#include <cassert>    // assert
#include <ranges>     // std::views::zip

namespace dse {

namespace {

// Represents the `type` and `config` fields of `perf_event_attr` that select one hardware event.
struct EventSelector {
  std::uint32_t type{};    // `PERF_TYPE_HARDWARE` or `PERF_TYPE_HW_CACHE`.
  std::uint64_t config{};  // The event within `type`.
};

// The events of the group, in `PerfCounterReading` field order.
constexpr std::array<EventSelector, 5> kEventSelectors{{
    {.type = PERF_TYPE_HARDWARE, .config = PERF_COUNT_HW_CPU_CYCLES},
    {.type = PERF_TYPE_HARDWARE, .config = PERF_COUNT_HW_INSTRUCTIONS},
    {.type = PERF_TYPE_HARDWARE, .config = PERF_COUNT_HW_BRANCH_MISSES},
    {.type = PERF_TYPE_HARDWARE, .config = PERF_COUNT_HW_CACHE_MISSES},
    // A cache event packs cache id, operation and result into one byte each (perf_event_open(2), `PERF_TYPE_HW_CACHE`).
    {.type = PERF_TYPE_HW_CACHE,
     .config =
         PERF_COUNT_HW_CACHE_L1D | (PERF_COUNT_HW_CACHE_OP_READ << 8U) | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16U)},
}};

//______________________________________________________________________________________
// Open one counter for `selector` on the calling thread, inside the group of `group_leader_descriptor` (`-1` opens
// a new group), and return its descriptor, or `-1` if the kernel refuses it.
int open_event(EventSelector selector, int group_leader_descriptor) {
  perf_event_attr event_attributes{};
  event_attributes.size = sizeof(perf_event_attr);
  event_attributes.type = selector.type;
  event_attributes.config = selector.config;
  // Only the leader starts disabled; the members follow the leader's enable and disable.
  event_attributes.disabled = group_leader_descriptor == -1 ? 1U : 0U;
  // Count user space only: the measured loops make no system calls, and kernel counting needs more privileges.
  event_attributes.exclude_kernel = 1U;
  event_attributes.exclude_hv = 1U;
  // A read on the leader returns the counts of the whole group in one call.
  event_attributes.read_format = PERF_FORMAT_GROUP;

  // pid 0 and cpu -1 = the calling thread on any CPU. glibc has no wrapper, so the call goes through `syscall`.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the kernel interface is variadic.
  const auto descriptor = syscall(SYS_perf_event_open, &event_attributes, 0, -1, group_leader_descriptor, 0UL);
  return static_cast<int>(descriptor);
}

}  // namespace

//______________________________________________________________________________________
PerfCounterGroup::PerfCounterGroup() {
  std::ranges::fill(event_file_descriptors_, -1);

  // The first event becomes the leader; every later event joins the leader's group.
  for (auto&& [event_descriptor, selector] : std::views::zip(event_file_descriptors_, kEventSelectors)) {
    event_descriptor = open_event(selector, event_file_descriptors_[0]);
    if (event_descriptor == -1) {
      // A partial group would mix events counted over different intervals, so the whole group is given up.
      close_all_events();
      return;
    }
  }
}

//______________________________________________________________________________________
PerfCounterGroup::~PerfCounterGroup() { close_all_events(); }

//______________________________________________________________________________________
bool PerfCounterGroup::are_all_events_open() const {
  return std::ranges::all_of(event_file_descriptors_, [](int event_descriptor) { return event_descriptor != -1; });
}

//______________________________________________________________________________________
void PerfCounterGroup::close_all_events() {
  for (int& event_descriptor : event_file_descriptors_) {
    if (event_descriptor != -1) {
      close(event_descriptor);
      event_descriptor = -1;
    }
  }
}

//______________________________________________________________________________________
void PerfCounterGroup::reset_and_enable_group() {
  assert(are_all_events_open() && "reset_and_enable_group() was called although the kernel refused the counters.");
  // `PERF_IOC_FLAG_GROUP` applies the request to every event of the leader's group.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the kernel interface is variadic.
  ioctl(event_file_descriptors_[0], PERF_EVENT_IOC_RESET, PERF_IOC_FLAG_GROUP);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the kernel interface is variadic.
  ioctl(event_file_descriptors_[0], PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
}

//______________________________________________________________________________________
PerfCounterReading PerfCounterGroup::disable_and_read_group() {
  assert(are_all_events_open() && "disable_and_read_group() was called although the kernel refused the counters.");
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the kernel interface is variadic.
  ioctl(event_file_descriptors_[0], PERF_EVENT_IOC_DISABLE, PERF_IOC_FLAG_GROUP);

  // With `PERF_FORMAT_GROUP`, a read returns the event count followed by one value per event, in opening order.
  std::array<std::uint64_t, 1 + kEventCount> group_values{};
  const ssize_t read_byte_count = read(event_file_descriptors_[0], group_values.data(), sizeof(group_values));
  if (read_byte_count != static_cast<ssize_t>(sizeof(group_values)) || group_values[0] != kEventCount) {
    return PerfCounterReading{};
  }
  return PerfCounterReading{.cycles = group_values[1],
                            .instructions = group_values[2],
                            .branch_misses = group_values[3],
                            .last_level_misses = group_values[4],
                            .level1_data_misses = group_values[5]};
}

//______________________________________________________________________________________
bool PerfCounterGroup::has_counters() const { return are_all_events_open(); }

//______________________________________________________________________________________
void PerfCounterGroup::start() {
  if (has_counters()) {
    reset_and_enable_group();
  }
}

//______________________________________________________________________________________
PerfCounterReading PerfCounterGroup::stop() { return has_counters() ? disable_and_read_group() : PerfCounterReading{}; }

}  // namespace dse
