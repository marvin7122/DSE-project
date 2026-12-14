#ifndef DSE_STREAMING_STORE_H
#define DSE_STREAMING_STORE_H

#include <emmintrin.h>  // _mm_loadu_si128, _mm_stream_si128, _mm_sfence

#include <cassert>  // assert
#include <cstddef>  // offsetof, std::size_t
#include <cstdint>  // std::uintptr_t

#include "join_tuple.h"  // dse::BuildTuple

namespace dse {

// The number of build tuples in one cache line of 64 bytes.
inline constexpr std::size_t kTuplesPerCacheLine = 64 / sizeof(BuildTuple);

//______________________________________________________________________________________
// Copy `source` to `target` with non-temporal stores: the processor writes to memory without reading the cache line
// first and without keeping it in the cache. This pays off only if the caller writes the whole line without a break.
//
// Another thread may read `target` only after the writing thread has called `finish_streaming_stores` and the two
// threads have synchronized, because non-temporal stores are not ordered with other stores. Requires: the address of
// `target` is a multiple of 16 bytes.
inline void stream_tuple(const BuildTuple& source, BuildTuple& target) {
  static_assert(offsetof(BuildTuple, carried_columns) == 16, "The two halves of a tuple must be 16 bytes each.");
  // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): the intrinsics take the address as a vector pointer.
  assert(reinterpret_cast<std::uintptr_t>(&target) % 16 == 0 &&
         "stream_tuple() got a target whose address is not a multiple of 16 bytes.");
  const __m128i first_half = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&source));
  const __m128i second_half = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&source.carried_columns));
  _mm_stream_si128(reinterpret_cast<__m128i*>(&target), first_half);
  _mm_stream_si128(reinterpret_cast<__m128i*>(&target.carried_columns), second_half);
  // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
}

//______________________________________________________________________________________
// Make all streaming stores of the calling thread visible before its later stores.
inline void finish_streaming_stores() { _mm_sfence(); }

}  // namespace dse

#endif  // DSE_STREAMING_STORE_H
