#ifndef DSE_JOIN_TUPLE_H
#define DSE_JOIN_TUPLE_H

#include <array>    // std::array
#include <cstddef>  // std::size_t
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

// Represents one tuple of the build side of a join: the join key, the payload that a match produces, and further
// attributes that the join carries along to its output. `kByteCount` is the size of the tuple.
template <std::size_t kByteCount>
struct SizedBuildTuple {
  static_assert(kByteCount == 32 || kByteCount == 64 || kByteCount == 128 || kByteCount == 256,
                "The hash tables are compiled for build tuples of 32, 64, 128 and 256 bytes.");

  JoinKey key{};      // The join attribute that probes compare against.
  Payload payload{};  // The data that a matching probe receives.
  // Further build-side attributes, for example the columns that the query projects; tables copy them with the tuple.
  std::array<std::uint64_t, (kByteCount - sizeof(JoinKey) - sizeof(Payload)) / sizeof(std::uint64_t)> carried_columns{};

  // Compare two tuples by all attributes.
  friend bool operator==(const SizedBuildTuple&, const SizedBuildTuple&) = default;
};

// Represents one tuple of the probe side of a join: the join key that the table is probed with, and the payload that
// every match of the probe tuple carries into the join output.
struct ProbeTuple {
  JoinKey key{};      // The join attribute that the probe compares against the build tuples.
  Payload payload{};  // The data that a matching build tuple is paired with, for example a row number.

  // Compare two probe tuples by key and payload.
  friend bool operator==(const ProbeTuple&, const ProbeTuple&) = default;
};

// Represents one output tuple of an inner join: the payload of one matching build tuple paired with the payload of
// the probe tuple that matched the build tuple. 16 bytes, so that materializing one match is two payload stores.
struct JoinedTuple {
  Payload build_payload{};  // The payload of the matching build tuple, for example its row number.
  Payload probe_payload{};  // The payload of the matching probe tuple, for example its row number.

  // Compare two joined tuples by both payloads.
  friend bool operator==(const JoinedTuple&, const JoinedTuple&) = default;
};

// The tuple of the paper's microbenchmarks (Birler et al., Section 4), so that every table moves as many bytes per
// tuple as in the paper: half a cache line, two tuples per 64-byte line.
using BuildTuple = SizedBuildTuple<32>;

static_assert(sizeof(BuildTuple) == 32 && sizeof(SizedBuildTuple<256>) == 256, "A build tuple must have no padding.");
static_assert(sizeof(ProbeTuple) == 16 && sizeof(JoinedTuple) == 16,
              "A probe tuple and a joined tuple are two 64-bit words each and must have no padding.");

}  // namespace dse

#endif  // DSE_JOIN_TUPLE_H
