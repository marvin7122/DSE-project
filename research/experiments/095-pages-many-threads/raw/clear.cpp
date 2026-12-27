// E095 diagnostic: 16 threads write 458 MiB in 2 MiB regions on huge pages, fresh from the kernel or already mapped.
// NOLINTBEGIN: a throwaway diagnostic that maps raw memory itself; only comments were added after the measurement.
#include <sys/mman.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <thread>
#include <vector>

int main() {
  constexpr std::size_t kThreadCount = 16;
  constexpr std::size_t kRegionBytes = std::size_t{2} << 20U;
  constexpr std::size_t kRegionsPerThread = 14;
  constexpr std::size_t kThreadBytes = kRegionBytes * kRegionsPerThread;
  for (int round = 0; round < 10; ++round) {
    void* const mapping = mmap(nullptr, kThreadBytes * kThreadCount + kRegionBytes, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
      return 1;
    }
    const auto first = (reinterpret_cast<std::uintptr_t>(mapping) + kRegionBytes - 1) / kRegionBytes * kRegionBytes;
    const std::span<std::uint64_t> words{reinterpret_cast<std::uint64_t*>(first), kThreadBytes * kThreadCount / 8};
    madvise(words.data(), words.size_bytes(), MADV_HUGEPAGE);
    for (const char* const state : {"fresh", "mapped"}) {
      const auto start = std::chrono::steady_clock::now();
      {
        std::vector<std::jthread> threads{};
        for (std::size_t t = 0; t < kThreadCount; ++t) {
          threads.emplace_back([part = words.subspan(t * kThreadBytes / 8, kThreadBytes / 8)] {
            std::uint64_t value = 0;
            for (std::uint64_t& word : part) {
              word = ++value;
            }
          });
        }
      }
      const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
      std::printf("%d,%s,%.2f\n", round, state, time.count());
    }
    munmap(mapping, kThreadBytes * kThreadCount + kRegionBytes);
  }
}
// NOLINTEND
