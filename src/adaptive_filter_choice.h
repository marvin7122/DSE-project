#ifndef DSE_ADAPTIVE_FILTER_CHOICE_H
#define DSE_ADAPTIVE_FILTER_CHOICE_H

#include <cassert>  // assert
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint8_t

namespace dse {

// Represents how a probe of a bucket table finds the buckets to search.
enum class ProbePath : std::uint8_t {
  kSearchEveryKey,  // Search the bucket of every key.
  kFilterFirst,     // Test the filters of the keys and search only the keys that pass.
};

// Represents the path of the next probe of one thread, chosen from the share of the keys without a match in the last
// one. The share is known after either path, because both find all matches, so no probe has to try the other path.
//
// The filter costs time for a key with a match and saves a bucket for a key without one. In the first series of E108 it
// cost 4 to 28 % when all keys matched and saved 13 to 48 % when half of them did; the limit of one key in eight lies
// between the two. Evidence: research/experiments/108-bucket-table-filter/, research/experiments/113-filter-repaired/,
// research/experiments/120-bucket-filter-judged/.
class AdaptiveFilterChoice {
 private:
  static constexpr std::size_t kKeysPerMissThatPays = 8;  // The filter pays from one miss in this many keys on.

  ProbePath next_path_{ProbePath::kSearchEveryKey};  // The first probe has no share to go by.

  //______________________________________________________________________________________
  // Return the chosen path.
  [[nodiscard]] ProbePath read_next_path() const { return next_path_; }

  //______________________________________________________________________________________
  // Choose `path` for the next probe.
  void choose(ProbePath path) { next_path_ = path; }

 public:
  //______________________________________________________________________________________
  // Return the path of the next probe.
  [[nodiscard]] ProbePath get_next_path() const { return read_next_path(); }

  //______________________________________________________________________________________
  // Choose the path of the next probe after a probe of `probe_count` keys of which `match_count` had a match. A probe
  // without keys changes nothing.
  void record_probe(std::size_t probe_count, std::size_t match_count) {
    assert(match_count <= probe_count && "record_probe() got more matches than keys.");
    if (probe_count == 0) {
      return;
    }
    const bool filter_pays = (probe_count - match_count) * kKeysPerMissThatPays >= probe_count;
    choose(filter_pays ? ProbePath::kFilterFirst : ProbePath::kSearchEveryKey);
  }
};

}  // namespace dse

#endif  // DSE_ADAPTIVE_FILTER_CHOICE_H
