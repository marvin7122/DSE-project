#ifndef DSE_DENSE_GROUPS_H
#define DSE_DENSE_GROUPS_H

#include <sys/mman.h>  // madvise, mmap, munmap

#include <atomic>       // std::atomic_ref, std::memory_order_relaxed
#include <cassert>      // assert
#include <cstddef>      // std::size_t
#include <cstdint>      // std::int64_t, std::uint64_t
#include <memory>       // std::unique_ptr
#include <new>          // std::bad_alloc
#include <span>         // std::span
#include <type_traits>  // std::is_trivially_copyable_v

#include "duckdb.hpp"

namespace dse {

// Represents an owned array of `T` whose bytes are zero. The kernel provides a page when it is touched first, so the
// parts of a large array that nobody uses cost neither time nor memory.
template <typename T>
class ZeroedArray {
  static_assert(std::is_trivially_copyable_v<T>, "Zero bytes must be a legal value.");

 private:
  // Represents the deallocation that matches `allocate`.
  struct Unmapper {
    std::size_t byte_count{};  // The size of the mapping.

    //______________________________________________________________________________________
    // Return the pages to the kernel. The raw pointer is dictated by the deleter interface.
    void operator()(T* elements) const { munmap(elements, byte_count); }
  };

  std::size_t element_count_;              // The number of elements.
  std::unique_ptr<T, Unmapper> elements_;  // The first element.

  //______________________________________________________________________________________
  // Return `element_count` elements from the kernel. Throw `std::bad_alloc` if there is not enough memory.
  [[nodiscard]] static std::unique_ptr<T, Unmapper> allocate(std::size_t element_count) {
    const std::size_t byte_count = element_count * sizeof(T);
    void* const storage = mmap(nullptr, byte_count, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-cstyle-cast,performance-no-int-to-ptr): the macro contains the cast.
    if (storage == MAP_FAILED) {
      throw std::bad_alloc{};
    }
    // The advice is a hint: with huge pages, the kernel is asked for memory less often.
    static_cast<void>(madvise(storage, byte_count, MADV_HUGEPAGE));
    return std::unique_ptr<T, Unmapper>{static_cast<T*>(storage), Unmapper{byte_count}};
  }

 public:
  //______________________________________________________________________________________
  // Construct an array of `element_count` elements. Requires: `element_count > 0`.
  explicit ZeroedArray(std::size_t element_count) : element_count_{element_count}, elements_{allocate(element_count)} {
    assert(element_count > 0 && "The kernel refuses a mapping without a byte.");
  }

  //______________________________________________________________________________________
  // Return all elements for writing.
  [[nodiscard]] std::span<T> get_elements() { return {elements_.get(), element_count_}; }

  //______________________________________________________________________________________
  // Return all elements for reading.
  [[nodiscard]] std::span<const T> get_elements() const { return {elements_.get(), element_count_}; }
};

// Represents a set of the numbers from 0 to a limit, to which several threads can add numbers at the same time.
class ConcurrentBitmap {
 public:
  static constexpr std::size_t kBitsPerWord = 64;  // The numbers per element of `get_words`.

 private:
  ZeroedArray<std::uint64_t> words_;  // Bit `n % 64` of word `n / 64` = whether the set contains `n`.

 public:
  //______________________________________________________________________________________
  // Construct the empty set of numbers below `limit`.
  explicit ConcurrentBitmap(std::size_t limit) : words_{(limit / kBitsPerWord) + 1} {}

  //______________________________________________________________________________________
  // Add `number`.
  void add(std::size_t number) {
    const std::atomic_ref<std::uint64_t> word{words_.get_elements()[number / kBitsPerWord]};
    const std::uint64_t bit = std::uint64_t{1} << (number % kBitsPerWord);
    // Most numbers are added often, so the test avoids that threads take the cache line from each other.
    if ((word.load(std::memory_order_relaxed) & bit) == 0) {
      word.fetch_or(bit, std::memory_order_relaxed);
    }
  }

  //______________________________________________________________________________________
  // Return whether the set contains `number`. Requires: no thread adds a number at the same time.
  [[nodiscard]] bool contains(std::size_t number) const {
    return ((words_.get_elements()[number / kBitsPerWord] >> (number % kBitsPerWord)) & 1U) != 0;
  }

  //______________________________________________________________________________________
  // Return the words of the set. Requires: no thread adds a number at the same time.
  [[nodiscard]] std::span<const std::uint64_t> get_words() const { return words_.get_elements(); }
};

// Represents one sum of 128 bits per group, to which several threads can add at the same time.
class ConcurrentSums {
 private:
  ZeroedArray<std::uint64_t> low_halves_;   // The low 64 bits of every sum.
  ZeroedArray<std::uint64_t> high_halves_;  // The high 64 bits, in two's complement; rarely written.

 public:
  //______________________________________________________________________________________
  // Construct the sums of `group_count` groups, all 0.
  explicit ConcurrentSums(std::size_t group_count) : low_halves_{group_count}, high_halves_{group_count} {}

  //______________________________________________________________________________________
  // Add `summand` to the sum of `group`.
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a group is unsigned and a summand is signed.
  void add(std::size_t group, std::int64_t summand) {
    const auto low_summand = static_cast<std::uint64_t>(summand);
    const std::uint64_t old_low_half =
        std::atomic_ref{low_halves_.get_elements()[group]}.fetch_add(low_summand, std::memory_order_relaxed);
    // The high half of a negative summand is -1, and an overflow of the low half carries 1. Both cancel each other as
    // long as the sum stays on one side of 0. The atomic additions give the right total in every order.
    const std::uint64_t carry = old_low_half + low_summand < old_low_half ? 1 : 0;
    const std::uint64_t high_summand = carry - (summand < 0 ? 1 : 0);
    if (high_summand != 0) {
      std::atomic_ref{high_halves_.get_elements()[group]}.fetch_add(high_summand, std::memory_order_relaxed);
    }
  }

  //______________________________________________________________________________________
  // Return the sum of `group`. Requires: no thread adds to it at the same time.
  [[nodiscard]] duckdb::hugeint_t get_sum(std::size_t group) const {
    return duckdb::hugeint_t{static_cast<std::int64_t>(high_halves_.get_elements()[group]),
                             low_halves_.get_elements()[group]};
  }
};

}  // namespace dse

#endif  // DSE_DENSE_GROUPS_H
