#ifndef DSE_THREAD_PINNING_H
#define DSE_THREAD_PINNING_H

#include <cstddef>  // std::size_t

namespace dse {

//______________________________________________________________________________________
// Pin the calling thread to CPU `cpu_index`, so that a benchmark controls which cores take part. This replaces any
// earlier restriction, for example the one that `taskset` sets.
// On a machine with fewer CPUs, such as a CI runner, the thread goes to CPU `cpu_index mod n` instead, with a warning
// on standard error (once per process), so that the benchmarks still run there. Their parallel numbers then share CPUs
// and prove nothing; the benchmark server has 32 CPUs, more than any benchmark uses, so nothing changes there. Throws
// `std::system_error` if the thread may not run on that CPU, for example because a cpuset excludes it.
void pin_calling_thread(std::size_t cpu_index);

}  // namespace dse

#endif  // DSE_THREAD_PINNING_H
