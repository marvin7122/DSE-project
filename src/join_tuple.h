#ifndef DSE_JOIN_TUPLE_H
#define DSE_JOIN_TUPLE_H

#include <array>    // std::array
#include <cstdint>  // std::uint32_t, std::uint64_t

namespace dse {

// Represents the join attribute of a tuple. A type of its own, so that a key cannot be passed as a payload.
struct JoinKey {
  std::uint64_t bits{};  // The key value; every 64-bit pattern is a legal key.

  // Compare two keys by value.
  friend bool operator==(const JoinKey&, const JoinKey&) = default;
};

// Represents a join attribute of 32 bits, such as an `INTEGER` column. A type of its own, so that the compiler selects
// the cheaper hash function for it (see `compute_key_hash`).
struct NarrowJoinKey {
  std::uint32_t bits{};  // The key value; every 32-bit pattern is a legal key.

  // Compare two keys by value.
  friend bool operator==(const NarrowJoinKey&, const NarrowJoinKey&) = default;
};

// Represents the data carried along with a join key, for example a row number.
struct Payload {
  std::uint64_t bits{};  // The payload value; every 64-bit pattern is legal.

  // Compare two payloads by value.
  friend bool operator==(const Payload&, const Payload&) = default;
};

// Represents one tuple of the build side of a join: the join key, the payload that a match produces, and two more
// attributes that the join carries along to its output.
//
// The tuple is 32 bytes, the tuple size of the paper's microbenchmarks (Birler et al., Section 4), so that every
// table moves as many bytes per tuple as in the paper: half a cache line, two tuples per 64-byte line.
struct BuildTuple {
  JoinKey key{};      // The join attribute that probes compare against.
  Payload payload{};  // The data that a matching probe receives.
  // Further build-side attributes, for example the columns that the query projects; tables copy them with the tuple.
  std::array<std::uint64_t, 2> carried_columns{};

  // Compare two tuples by all attributes.
  friend bool operator==(const BuildTuple&, const BuildTuple&) = default;
};

static_assert(sizeof(BuildTuple) == 32, "The paper's microbenchmarks use 32-byte tuples.");

}  // namespace dse

#endif  // DSE_JOIN_TUPLE_H
