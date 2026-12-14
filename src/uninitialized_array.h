#ifndef DSE_UNINITIALIZED_ARRAY_H
#define DSE_UNINITIALIZED_ARRAY_H

#include <sys/mman.h>  // madvise, MADV_HUGEPAGE

#include <cstddef>                       // std::size_t
#include <experimental/propagate_const>  // std::experimental::propagate_const
#include <memory>                        // std::unique_ptr
#include <new>                           // operator new, operator delete, std::align_val_t
#include <span>                          // std::span
#include <type_traits>                   // std::is_trivially_copyable_v, std::is_trivially_destructible_v

namespace dse {

// Represents an owned array of `T` whose elements are not initialized by the array.
// Requires: every element is written before it is read. A moved-from array may only be destroyed or assigned to.
//
// A `std::vector` writes every element once on creation. If the owner overwrites every element anyway, that pass over
// the memory is wasted. A large block comes from the kernel as untouched pages, so without the pass the owner's write
// is the first access to each page (Birler et al., Section 3.5).
//
// `T` must be trivially copyable and trivially destructible. Storage from `operator new` implicitly holds objects of
// such a type, so a plain assignment may write them (C++20, P0593).
template <typename T>
class UninitializedArray {
  static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>,
                "UninitializedArray needs an implicit-lifetime element type that can live in raw storage.");

 private:
  static constexpr std::size_t kCacheLineBytes = 64;                    // The alignment of small arrays.
  static constexpr std::size_t kHugePageBytes = std::size_t{2} << 20U;  // The size of an x86-64 huge page.

  // Represents the deallocation that matches the aligned `operator new` in `allocate`.
  struct AlignedDeleter {
    std::align_val_t alignment{kCacheLineBytes};  // The alignment that the storage was allocated with.

    //______________________________________________________________________________________
    // Free the storage that `allocate` returned. The raw pointer is dictated by the deleter interface.
    void operator()(T* elements) const { ::operator delete(elements, alignment); }
  };

  std::size_t element_count_;  // The number of elements.
  // The first element; `propagate_const` makes it read-only in `const` member functions.
  std::experimental::propagate_const<std::unique_ptr<T, AlignedDeleter>> elements_;

  //______________________________________________________________________________________
  // Return uninitialized storage for `element_count` elements, so that the constructor can take ownership of it.
  //
  // Optimization E004: an array of at least 2 MiB asks the kernel for huge pages. One TLB entry then covers 2 MiB
  // instead of 4 KiB, so random probes into a large table cause fewer page walks.
  // Source: Birler et al., Section 3.3.1 (huge pages); madvise(2), `MADV_HUGEPAGE`.
  // Evidence: research/experiments/004-huge-pages/ab.csv.
  [[nodiscard]] static std::unique_ptr<T, AlignedDeleter> allocate(std::size_t element_count) {
    const std::size_t element_byte_count = element_count * sizeof(T);
    const bool uses_huge_pages = element_byte_count >= kHugePageBytes;
    const std::size_t alignment_bytes = uses_huge_pages ? kHugePageBytes : kCacheLineBytes;
    // Round up to whole pages of the chosen kind, so that the end of a large array lies on a huge page as well.
    const std::size_t storage_byte_count =
        (element_byte_count + alignment_bytes - 1) / alignment_bytes * alignment_bytes;

    // `operator new` returns untyped storage; this is the one place that converts it to `T*`.
    void* const storage = ::operator new(storage_byte_count, std::align_val_t{alignment_bytes});
    if (uses_huge_pages) {
      // The advice is a hint. If the kernel refuses it, the array works the same with 4 KiB pages.
      static_cast<void>(madvise(storage, storage_byte_count, MADV_HUGEPAGE));
    }
    return std::unique_ptr<T, AlignedDeleter>{static_cast<T*>(storage),
                                              AlignedDeleter{std::align_val_t{alignment_bytes}}};
  }

  //______________________________________________________________________________________
  // Return the owned storage for writing.
  [[nodiscard]] std::span<T> view_storage() { return std::span<T>{elements_.get(), element_count_}; }

  //______________________________________________________________________________________
  // Return the owned storage for reading.
  [[nodiscard]] std::span<const T> view_storage() const { return std::span<const T>{elements_.get(), element_count_}; }

 public:
  //______________________________________________________________________________________
  // Construct an array of `element_count` uninitialized elements.
  explicit UninitializedArray(std::size_t element_count)  // Forbids `UninitializedArray<T> array = 5;`.
      : element_count_{element_count}, elements_{allocate(element_count)} {}

  //______________________________________________________________________________________
  // Return all elements, so that the owner can write them.
  [[nodiscard]] std::span<T> get_elements() { return view_storage(); }

  //______________________________________________________________________________________
  // Return all elements for reading.
  // Requires: the elements that the caller reads have been written.
  [[nodiscard]] std::span<const T> get_elements() const { return view_storage(); }
};

}  // namespace dse

#endif  // DSE_UNINITIALIZED_ARRAY_H
