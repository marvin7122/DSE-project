#ifndef DSE_STORAGE_CHOICE_H
#define DSE_STORAGE_CHOICE_H

#include <cassert>   // assert
#include <cmath>     // std::isgreaterequal, std::islessequal
#include <cstddef>   // std::size_t
#include <cstdint>   // std::uint8_t
#include <expected>  // std::expected, std::unexpected
#include <span>      // std::span
#include <utility>   // std::forward, std::in_place_type
#include <variant>   // std::variant, std::visit, std::holds_alternative

#include "chained_hash_table.h"    // dse::BasicChainedHashTable
#include "join_tuple.h"            // dse::SizedBuildTuple
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable

namespace dse {

// Represents how a join table stores its build tuples.
enum class StorageChoice : std::uint8_t {
  kCopied,  // The unchained table: a second copy places the tuples of a slot next to each other.
  kLinked,  // The chained table: every tuple is written once and linked.
};

// Represents what a query optimizer expects of the probe side of a join. Every object holds legal values.
class ProbeEstimate {
 public:
  // Represents the numbers of an estimate before `create` has checked them.
  struct Values {
    double probes_per_build_tuple{};  // The number of probe tuples divided by the number of build tuples, at least 0.
    double hit_fraction{};            // The share of probe tuples with a match, in `[0, 1]`.
    double matches_per_hit{1.0};      // The number of matches of a probe tuple that has a match, at least 1.
  };

  // Represents why `create` rejected its values. The values are checked in this order.
  enum class CreateError : std::uint8_t {
    kIllegalProbeCount,   // The number of probes per build tuple is negative or not a number.
    kIllegalHitFraction,  // The hit fraction is outside of `[0, 1]`.
    kIllegalMatchCount,   // A probe that finds a partner finds at least one.
  };

 private:
  Values values_;  // The numbers, which `create` has checked.

  //______________________________________________________________________________________
  // Store `values`.
  explicit ProbeEstimate(const Values& values) : values_{values} {
    assert(values.probes_per_build_tuple >= 0.0 && values.hit_fraction >= 0.0 && values.hit_fraction <= 1.0 &&
           values.matches_per_hit >= 1.0 && "create() let an illegal value pass.");
  }

  //______________________________________________________________________________________
  // Return the number of probe tuples with a match per build tuple.
  [[nodiscard]] double compute_hits() const { return values_.probes_per_build_tuple * values_.hit_fraction; }

  //______________________________________________________________________________________
  // Return the number of probe tuples without a match per build tuple.
  [[nodiscard]] double compute_misses() const { return values_.probes_per_build_tuple * (1.0 - values_.hit_fraction); }

  //______________________________________________________________________________________
  // Return the number of matches behind the first match of a probe tuple, per build tuple.
  [[nodiscard]] double compute_further_matches() const { return compute_hits() * (values_.matches_per_hit - 1.0); }

 public:
  //______________________________________________________________________________________
  // Return the estimate with these values, or the first reason why they are illegal.
  [[nodiscard]] static std::expected<ProbeEstimate, CreateError> create(const Values& values) {
    // `isgreaterequal` and `islessequal` are false for a value that is not a number.
    if (!std::isgreaterequal(values.probes_per_build_tuple, 0.0)) {
      return std::unexpected{CreateError::kIllegalProbeCount};
    }
    const bool hit_fraction_is_legal =
        std::isgreaterequal(values.hit_fraction, 0.0) && std::islessequal(values.hit_fraction, 1.0);
    if (!hit_fraction_is_legal) {
      return std::unexpected{CreateError::kIllegalHitFraction};
    }
    if (!std::isgreaterequal(values.matches_per_hit, 1.0)) {
      return std::unexpected{CreateError::kIllegalMatchCount};
    }
    return ProbeEstimate{values};
  }

  //______________________________________________________________________________________
  // Return the number of probe tuples with a match per build tuple.
  [[nodiscard]] double get_hits_per_build_tuple() const { return compute_hits(); }

  //______________________________________________________________________________________
  // Return the number of probe tuples without a match per build tuple.
  [[nodiscard]] double get_misses_per_build_tuple() const { return compute_misses(); }

  //______________________________________________________________________________________
  // Return the number of matches behind the first match of a probe tuple, per build tuple.
  [[nodiscard]] double get_further_matches_per_build_tuple() const { return compute_further_matches(); }
};

// Represents what copied tuples cost and save compared to linked tuples, in nanoseconds with one thread.
struct StorageCosts {
  double copy_per_build_tuple{};      // The additional build time per tuple.
  double saving_per_hit{};            // The time saved by a probe for its first match.
  double saving_per_further_match{};  // The time saved by a probe for every match behind the first one.
  double saving_per_miss{};           // The time saved by a probe without a match.
};

//______________________________________________________________________________________________________________________
// Return the costs for tuples of `kByteCount` bytes.
//
// The numbers were fixed before experiment 044 was measured. The first three come from experiment 015 (720'720 tuples
// of the given size), the time without a match comes from experiment 030, which measured only tuples of 32 bytes.
// Limitation: for much smaller or larger tables, the numbers differ.
template <std::size_t kByteCount>
[[nodiscard]] constexpr StorageCosts get_storage_costs() {
  constexpr double kSavingPerMiss = 1.0;
  if constexpr (kByteCount == 32) {
    return {.copy_per_build_tuple = 1.9,
            .saving_per_hit = 7.2,
            .saving_per_further_match = 3.2,
            .saving_per_miss = kSavingPerMiss};
  } else if constexpr (kByteCount == 64) {
    return {.copy_per_build_tuple = 5.9,
            .saving_per_hit = 5.7,
            .saving_per_further_match = 15.5,
            .saving_per_miss = kSavingPerMiss};
  } else if constexpr (kByteCount == 128) {
    return {.copy_per_build_tuple = 15.1,
            .saving_per_hit = 5.2,
            .saving_per_further_match = 15.9,
            .saving_per_miss = kSavingPerMiss};
  } else {
    static_assert(kByteCount == 256, "The storage costs are known for tuples of 32, 64, 128 and 256 bytes.");
    return {.copy_per_build_tuple = 41.5,
            .saving_per_hit = 4.5,
            .saving_per_further_match = 15.2,
            .saving_per_miss = kSavingPerMiss};
  }
}

//______________________________________________________________________________________________________________________
// Return the storage with the lower expected time for build and probes together: the copy pays off if the probes save
// more time than the copy costs.
template <std::size_t kByteCount>
[[nodiscard]] StorageChoice choose_storage(const ProbeEstimate& estimate) {
  // Nothing is assumed about the argument: every `ProbeEstimate` holds legal values.
  constexpr StorageCosts kCosts = get_storage_costs<kByteCount>();
  const double saved_nanoseconds = (estimate.get_hits_per_build_tuple() * kCosts.saving_per_hit) +
                                   (estimate.get_further_matches_per_build_tuple() * kCosts.saving_per_further_match) +
                                   (estimate.get_misses_per_build_tuple() * kCosts.saving_per_miss);
  return saved_nanoseconds > kCosts.copy_per_build_tuple ? StorageChoice::kCopied : StorageChoice::kLinked;
}

// Represents a join table that chooses between copied and linked tuples when it is built.
template <std::size_t kByteCount>
class AutomaticStorageTable {
 private:
  using Tuple = SizedBuildTuple<kByteCount>;  // The build tuple of the given size.
  using AnyTable = std::variant<BasicUnchainedHashTable<Tuple>, BasicChainedHashTable<Tuple>>;

  AnyTable table_;  // The table with the storage that `choose_storage` selected.

  //______________________________________________________________________________________
  // Return the table with the storage that suits `estimate`.
  [[nodiscard]] static AnyTable build(std::span<const Tuple> build_tuples, const ProbeEstimate& estimate) {
    if (choose_storage<kByteCount>(estimate) == StorageChoice::kCopied) {
      return AnyTable{std::in_place_type<BasicUnchainedHashTable<Tuple>>, build_tuples};
    }
    return AnyTable{std::in_place_type<BasicChainedHashTable<Tuple>>, build_tuples};
  }

  //______________________________________________________________________________________
  // Return the table.
  [[nodiscard]] const AnyTable& read_table() const { return table_; }

 public:
  //______________________________________________________________________________________
  // Construct the table from all tuples of the build side. The table copies the tuples.
  // Requires: `build_tuples.size() <= 2^32 / 1.125`, as for the unchained table.
  AutomaticStorageTable(std::span<const Tuple> build_tuples, const ProbeEstimate& estimate)
      : table_{build(build_tuples, estimate)} {}

  //______________________________________________________________________________________
  // Return the storage that was chosen.
  [[nodiscard]] StorageChoice get_storage() const {
    return std::holds_alternative<BasicUnchainedHashTable<Tuple>>(read_table()) ? StorageChoice::kCopied
                                                                                : StorageChoice::kLinked;
  }

  //______________________________________________________________________________________
  // Call `visitor` with the chosen table and return its result. A caller puts its whole probe loop into `visitor`, so
  // that the choice costs one branch per join and not one per probe.
  template <typename Visitor>
  decltype(auto) visit_table(Visitor&& visitor) const {
    return std::visit(std::forward<Visitor>(visitor), read_table());
  }
};

}  // namespace dse

#endif  // DSE_STORAGE_CHOICE_H
