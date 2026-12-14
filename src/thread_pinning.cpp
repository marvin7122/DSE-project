#include "thread_pinning.h"

#include <sched.h>  // sched_setaffinity, cpu_set_t

#include <cerrno>        // errno
#include <system_error>  // std::system_error, std::generic_category

namespace dse {

//______________________________________________________________________________________
void pin_calling_thread(std::size_t cpu_index) {
  cpu_set_t allowed_cpus{};
  CPU_SET(cpu_index, &allowed_cpus);
  if (sched_setaffinity(0, sizeof(allowed_cpus), &allowed_cpus) != 0) {
    throw std::system_error{errno, std::generic_category(), "sched_setaffinity"};
  }
}

}  // namespace dse
