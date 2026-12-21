#include "thread_pinning.h"

#include <sched.h>   // sched_setaffinity, cpu_set_t
#include <unistd.h>  // sysconf, _SC_NPROCESSORS_ONLN

#include <cerrno>        // errno
#include <iostream>      // std::cerr
#include <mutex>         // std::once_flag, std::call_once
#include <system_error>  // std::system_error, std::generic_category

namespace dse {

//______________________________________________________________________________________
void pin_calling_thread(std::size_t cpu_index) {
  // Wrap around on a machine with fewer CPUs (see the header): a benchmark that pins worker `w` to CPU `w` would
  // otherwise stop with an error on a CI runner with 4 CPUs.
  const auto online_cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
  std::size_t pinned_cpu = cpu_index;
  if (online_cpu_count > 0 && cpu_index >= static_cast<std::size_t>(online_cpu_count)) {
    pinned_cpu = cpu_index % static_cast<std::size_t>(online_cpu_count);
    static std::once_flag warning_flag;
    std::call_once(warning_flag, [online_cpu_count] {
      std::cerr << "warning: only " << online_cpu_count
                << " CPUs: threads share CPUs, so parallel results are no evidence\n";
    });
  }
  cpu_set_t allowed_cpus{};
  CPU_SET(pinned_cpu, &allowed_cpus);
  if (sched_setaffinity(0, sizeof(allowed_cpus), &allowed_cpus) != 0) {
    throw std::system_error{errno, std::generic_category(), "sched_setaffinity"};
  }
}

}  // namespace dse
