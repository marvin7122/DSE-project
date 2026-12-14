#ifndef DSE_THREAD_PINNING_H
#define DSE_THREAD_PINNING_H

#include <cstddef>  // std::size_t

namespace dse {

//______________________________________________________________________________________
// Pin the calling thread to CPU `cpu_index`, so that a benchmark controls which cores take part. This replaces any
// earlier restriction, for example the one that `taskset` sets.
// Throws `std::system_error` if the thread may not run on that CPU, for example because the machine has fewer CPUs.
void pin_calling_thread(std::size_t cpu_index);

}  // namespace dse

#endif  // DSE_THREAD_PINNING_H
