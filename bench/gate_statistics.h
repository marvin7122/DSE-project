#ifndef DSE_GATE_STATISTICS_H
#define DSE_GATE_STATISTICS_H

// The statistics of the per-query gate (`research/PROTOCOL.md`, "Per-query gate").
//
// Each round starts the baseline and a candidate next to each other, so their ratio is free of what changes slowly on
// the machine. The logarithms of these paired ratios are summarised by a 20 % trimmed mean, which a few disturbed
// rounds cannot move far, and a bootstrap over the rounds gives the 95 % interval of the slowdown. A verdict is only
// given if that interval is narrow against the limit, so that a passed query says more than "too noisy to tell".

#include <algorithm>  // std::ranges::sort, std::min, std::max
#include <cassert>    // assert
#include <cmath>      // std::exp, std::ceil
#include <cstddef>    // std::size_t
#include <cstdint>    // std::uint8_t, std::uint64_t
#include <numeric>    // std::reduce
#include <random>     // std::mt19937_64, std::uniform_int_distribution
#include <span>       // std::span
#include <utility>    // std::move
#include <vector>     // std::vector

namespace dse::gate {

// Represents the paired log ratios of candidate to baseline of one query, grouped by candidate binary. Several binaries
// are several code layouts of one source; each counts the same, whatever its number of rounds.
class PairedLogRatios {
 private:
  std::vector<std::vector<double>> strata_{};  // `strata_[b][r]` = log ratio of round `r` with candidate binary `b`.

  //______________________________________________________________________________________
  // Return the groups of ratios.
  [[nodiscard]] const std::vector<std::vector<double>>& read_strata() const { return strata_; }

  //______________________________________________________________________________________
  // Append `log_ratio` to the group `binary_index`, creating the groups up to it.
  void append(std::size_t binary_index, double log_ratio) {
    if (binary_index >= strata_.size()) {
      strata_.resize(binary_index + 1);
    }
    strata_[binary_index].push_back(log_ratio);
  }

 public:
  //______________________________________________________________________________________
  // Add the `log_ratio` of one round, measured with the candidate binary `binary_index`.
  void add(std::size_t binary_index, double log_ratio) {
    assert(std::isfinite(log_ratio) && "add() got a ratio of a time that is not positive.");
    append(binary_index, log_ratio);
  }

  //______________________________________________________________________________________
  // Return the ratios, grouped by candidate binary. A group of a binary without a round is empty.
  [[nodiscard]] const std::vector<std::vector<double>>& get_strata() const { return read_strata(); }

  //______________________________________________________________________________________
  // Return the number of rounds.
  [[nodiscard]] std::size_t get_round_count() const {
    std::size_t round_count = 0;
    for (const std::vector<double>& stratum : read_strata()) {
      round_count += stratum.size();
    }
    return round_count;
  }
};

// Represents the slowdown of the candidate, 0.01 for 1 % slower, with the ends of its 95 % interval.
struct Estimate {
  double slowdown{0};  // The estimate from all rounds.
  double lower{0};     // The 2.5 % quantile of the bootstrap.
  double upper{0};     // The 97.5 % quantile of the bootstrap.

  //______________________________________________________________________________________
  // Return half of the width of the interval.
  [[nodiscard]] double get_half_width() const { return (upper - lower) / 2; }
};

// Represents what the gate says about one query.
enum class Verdict : std::uint8_t {
  kWithinLimit,  // The interval is narrow enough and the slowdown is at most the limit.
  kOverLimit,    // The interval is narrow enough and the slowdown is above the limit.
  kImprecise,    // The interval is too wide to say either.
};

//______________________________________________________________________________________
// Return the mean of `values` without the lowest and the highest fifth, so that a few disturbed rounds do not move it.
// Requires: `values` is not empty. Sorts `values`.
[[nodiscard]] inline double compute_trimmed_mean(std::span<double> values) {
  assert(!values.empty() && "compute_trimmed_mean() got no values.");
  std::ranges::sort(values);
  const std::size_t cut = values.size() / 5;
  const std::span<const double> kept = std::span<const double>{values}.subspan(cut, values.size() - (2 * cut));
  return std::reduce(kept.begin(), kept.end(), 0.0) / static_cast<double>(kept.size());
}

//______________________________________________________________________________________
// Return the slowdown that `ratios` show, with its interval from 1000 bootstrap samples. The samples are drawn inside
// each group, with a fixed seed, so that the same ratios give the same answer. Requires: at least one round.
[[nodiscard]] inline Estimate estimate_slowdown(const PairedLogRatios& ratios) {
  assert(ratios.get_round_count() > 0 && "estimate_slowdown() got no rounds.");
  constexpr std::size_t kSampleCount = 1000;
  std::vector<std::vector<double>> strata{};
  for (const std::vector<double>& stratum : ratios.get_strata()) {
    if (!stratum.empty()) {
      strata.push_back(stratum);
    }
  }
  const double stratum_count = static_cast<double>(strata.size());
  double estimate = 0;
  for (std::vector<double>& stratum : strata) {
    estimate += compute_trimmed_mean(stratum) / stratum_count;
  }
  std::mt19937_64 generator{1};
  std::vector<double> sample_means(kSampleCount, 0.0);
  std::vector<double> sample{};
  for (double& sample_mean : sample_means) {
    for (const std::vector<double>& stratum : strata) {
      std::uniform_int_distribution<std::size_t> draw{0, stratum.size() - 1};
      sample.resize(stratum.size());
      for (double& value : sample) {
        value = stratum[draw(generator)];
      }
      sample_mean += compute_trimmed_mean(sample) / stratum_count;
    }
  }
  std::ranges::sort(sample_means);
  return Estimate{.slowdown = std::exp(estimate) - 1,
                  .lower = std::exp(sample_means[kSampleCount * 25 / 1000]) - 1,
                  .upper = std::exp(sample_means[(kSampleCount * 975 / 1000) - 1]) - 1};
}

//______________________________________________________________________________________
// Return the verdict on `estimate` for the largest allowed slowdown `limit`. The interval counts as narrow enough if
// its half width is at most half of the limit. Requires: `limit > 0`.
[[nodiscard]] inline Verdict judge(const Estimate& estimate, double limit) {
  assert(limit > 0 && "judge() got a limit that is not positive.");
  if (estimate.get_half_width() > limit / 2) {
    return Verdict::kImprecise;
  }
  return estimate.slowdown > limit ? Verdict::kOverLimit : Verdict::kWithinLimit;
}

// Represents how precise a query was measured against how precise it has to be.
struct Precision {
  double half_width{0};  // Of the 95 % interval of the slowdown.
  double limit{0};       // The largest allowed slowdown.
};

//______________________________________________________________________________________
// Return the number of rounds that bring the half width down to half of `limit`, if `round_count` rounds gave
// the half width of `precision`. The half width falls with the square root of the number of rounds; half again as many
// rounds are added as a margin, because the half width of a pilot is itself uncertain. Requires: `limit > 0` and
// `round_count > 0`.
[[nodiscard]] inline std::size_t plan_round_count(std::size_t round_count, const Precision& precision) {
  assert(precision.limit > 0 && round_count > 0 && "plan_round_count() needs a positive limit and a pilot.");
  const double excess = precision.half_width / (precision.limit / 2);
  return static_cast<std::size_t>(std::ceil(static_cast<double>(round_count) * excess * excess * 1.5));
}

//______________________________________________________________________________________
// Return the number of rounds of a query that got no verdict after `round_count` rounds: as many as `precision`, that
// of the narrower of its two intervals, asks for, at least ten more, and at most `most_rounds`. Whether rounds are
// added depends only on the width of the intervals, never on the slowdown. Requires: as `plan_round_count()`.
[[nodiscard]] inline std::size_t extend_round_count(std::size_t round_count, const Precision& precision,
                                                    std::size_t most_rounds) {
  const std::size_t needed = plan_round_count(round_count, precision);
  return std::min(most_rounds, std::max(round_count + 10, needed));
}

}  // namespace dse::gate

#endif  // DSE_GATE_STATISTICS_H
