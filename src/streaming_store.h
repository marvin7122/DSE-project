#ifndef DSE_STREAMING_STORE_H
#define DSE_STREAMING_STORE_H

#include <emmintrin.h>  // _mm_loadu_si128, _mm_stream_si128, _mm_sfence

#include <cassert>  // assert
#include <cstddef>  // std::byte, std::size_t
#include <cstdint>  // std::uintptr_t
#include <ranges>   // std::views::iota
#include <span>     // std::span, std::as_bytes, std::as_writable_bytes

#include "join_tuple.h"  // dse::SizedBuildTuple

namespace dse {

//______________________________________________________________________________________________________________________
// Copy `source` to `target` with non-temporal stores: the processor writes to memory without reading the cache line
// first and without keeping it in the cache. This pays off only if the caller writes the whole line without a break.
//
// Another thread may read `target` only after the writing thread has called `finish_streaming_stores` and the two
// threads have synchronized, because non-temporal stores are not ordered with other stores. Requires: the address of
// `target` is a multiple of 16 bytes.
template <std::size_t kByteCount, typename Key>
inline void stream_tuple(const SizedBuildTuple<kByteCount, Key>& source, SizedBuildTuple<kByteCount, Key>& target) {
  const std::span<const std::byte, kByteCount> source_bytes{std::as_bytes(std::span{&source, 1})};
  const std::span<std::byte, kByteCount> target_bytes{std::as_writable_bytes(std::span{&target, 1})};

  // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): the intrinsics take the address as a vector pointer.
  assert(reinterpret_cast<std::uintptr_t>(&target) % sizeof(__m128i) == 0 &&
         "stream_tuple() got a target whose address is not a multiple of 16 bytes.");

  for (const std::size_t vector_index : std::views::iota(std::size_t{0}, kByteCount / sizeof(__m128i))) {
    const std::size_t first_byte = vector_index * sizeof(__m128i);
    const __m128i vector = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&source_bytes[first_byte]));
    _mm_stream_si128(reinterpret_cast<__m128i*>(&target_bytes[first_byte]), vector);
  }
  // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
}

//______________________________________________________________________________________
// Make all streaming stores of the calling thread visible before its later stores.
inline void finish_streaming_stores() { _mm_sfence(); }

}  // namespace dse

#endif  // DSE_STREAMING_STORE_H
