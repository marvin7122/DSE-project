#ifndef DSE_HASH_JOIN_H
#define DSE_HASH_JOIN_H

#include <concepts>  // std::same_as
#include <cstddef>   // std::size_t
#include <span>      // std::span
#include <vector>    // std::vector

#include "join_tuple.h"  // dse::JoinedTuple, dse::JoinKey, dse::Payload, dse::ProbeTuple

namespace dse {

// Represents a match visitor that ignores the payload of every match. The visitor exists as a named type only so
// that the `JoinBuildTable` concept below can probe a table with one concrete callable type.
struct PayloadIgnoringMatchVisitor {
  //______________________________________________________________________________________
  // Ignore the payload of one match, so that concept checking needs no match output.
  void operator()(Payload /*matching_payload*/) const {}
};

// Represents a hash table that a hash join can use as its build side: the table visits the payload of every tuple
// stored under a key (`for_each_match`) and counts the tuples stored under a key (`count_matches`).
//
// The `for_each_match` requirement names the concrete `PayloadIgnoringMatchVisitor` instead of quantifying over
// every callable that accepts a `Payload`, because a concept cannot express "for every callable type". A table
// whose `for_each_match` is generic over the visitor type, as all three tables of this project are, accepts the
// lambda of `hash_join` exactly when the table accepts the probe visitor, because both visitors are callable
// with one `Payload`. A table that only accepted the probe visitor would pass the concept and still fail inside
// `hash_join`; the concept therefore states the shape of the probe, not a proof for every visitor type.
//
// `count_matches` belongs to the concept because `semi_join` and `anti_join` test existence through the match
// count (see the limitation at `semi_join`).
template <typename Table>
concept JoinBuildTable = requires(const Table& table, JoinKey key, PayloadIgnoringMatchVisitor visitor) {
  table.for_each_match(key, visitor);
  { table.count_matches(key) } -> std::same_as<std::size_t>;
};

//______________________________________________________________________________________
// Return one joined tuple per pair of a probe tuple and a build tuple of `table` with the same key (an inner
// join), by probing `table` once per probe tuple and materializing every match as one 16-byte payload pair.
// A probe tuple with `m` matching build tuples contributes `m` joined tuples; a probe tuple without a match
// contributes none. The output follows probe order, and the matches of one probe tuple follow the scan order of
// `table`, which is unspecified, so a caller must not rely on the order of the joined tuples.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<JoinedTuple> hash_join(const Table& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span yields empty output.
  // `joined_tuples` holds one payload pair per match found so far, in probe order; the pair count is unknown
  // before probing, so the vector grows as matches arrive instead of reserving a guessed size.
  std::vector<JoinedTuple> joined_tuples{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    // On a filter miss the probe returns before the visitor runs, so a rejected probe tuple touches no output.
    table.for_each_match(probe_tuple.key, [&joined_tuples, &probe_tuple](Payload build_payload) {
      joined_tuples.push_back(JoinedTuple{.build_payload = build_payload, .probe_payload = probe_tuple.payload});
    });
  }
  return joined_tuples;
}

//______________________________________________________________________________________
// Return the payload of every probe tuple that has at least one matching build tuple in `table` (a semi join),
// in probe order, one payload per probe tuple no matter how many build tuples match the probe tuple.
//
// Limitation: existence is `count_matches(key) > 0`, because `for_each_match` offers no way to stop a probe
// after the first match without changing the probe of every table. A probe tuple whose key has `m` build tuples
// therefore still costs the scan of all `m` duplicates, only the materialization of `m` joined tuples is saved.
// An early-exit probe is a separate experiment (research/experiments/034-hash-join-operator/README.md).
template <JoinBuildTable Table>
[[nodiscard]] std::vector<Payload> semi_join(const Table& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span yields empty output.
  // `matching_probe_payloads` holds the payload of every probe tuple with a match so far, in probe order.
  std::vector<Payload> matching_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    if (table.count_matches(probe_tuple.key) > 0) {
      matching_probe_payloads.push_back(probe_tuple.payload);
    }
  }
  return matching_probe_payloads;
}

//______________________________________________________________________________________
// Return the payload of every probe tuple that has no matching build tuple in `table` (an anti join), in probe
// order. Together, `semi_join` and `anti_join` partition the probe payloads: every probe payload occurs in
// exactly one of the two outputs. Existence is tested through `count_matches`, with the duplicate-scan cost
// stated at `semi_join`.
template <JoinBuildTable Table>
[[nodiscard]] std::vector<Payload> anti_join(const Table& table, std::span<const ProbeTuple> probe_tuples) {
  // Nothing is assumed about the arguments: every key is legal, and an empty probe span yields empty output.
  // `unmatched_probe_payloads` holds the payload of every probe tuple without a match so far, in probe order.
  std::vector<Payload> unmatched_probe_payloads{};
  for (const ProbeTuple& probe_tuple : probe_tuples) {
    if (table.count_matches(probe_tuple.key) == 0) {
      unmatched_probe_payloads.push_back(probe_tuple.payload);
    }
  }
  return unmatched_probe_payloads;
}

}  // namespace dse

#endif  // DSE_HASH_JOIN_H
