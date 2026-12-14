#ifndef DSE_UNINITIALIZED_ARRAY_H
#define DSE_UNINITIALIZED_ARRAY_H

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
  static constexpr std::size_t kAlignmentBytes = 64;  // One cache line, so that no element block straddles two lines.

  // Represents the deallocation that matches the aligned `operator new` in `allocate`.
  struct AlignedDeleter {
    //______________________________________________________________________________________
    // Free the storage that `allocate` returned. The raw pointer is dictated by the deleter interface.
    void operator()(T* elements) const { ::operator delete(elements, std::align_val_t{kAlignmentBytes}); }
  };

  std::size_t element_count_;  // The number of elements.
  // The first element; `propagate_const` makes it read-only in `const` member functions.
  std::experimental::propagate_const<std::unique_ptr<T, AlignedDeleter>> elements_;

  //______________________________________________________________________________________
  // Return uninitialized storage for `element_count` elements, so that the constructor can take ownership of it.
  [[nodiscard]] static std::unique_ptr<T, AlignedDeleter> allocate(std::size_t element_count) {
    // `operator new` returns untyped storage; this is the one place that converts it to `T*`.
    return std::unique_ptr<T, AlignedDeleter>{
        static_cast<T*>(::operator new(element_count * sizeof(T), std::align_val_t{kAlignmentBytes}))};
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
