#include "../bench/gate_statistics.h"  // dse::gate

#include <gtest/gtest.h>

#include <cmath>    // std::log
#include <cstddef>  // std::size_t
#include <vector>   // std::vector

namespace {

using dse::gate::estimate_slowdown;
using dse::gate::judge;
using dse::gate::PairedLogRatios;
using dse::gate::Verdict;

// Represents the rounds that a test judges.
struct Rounds {
  double ratio{1};             // The ratio of an undisturbed round.
  double spread{0};            // The most that a round differs from it.
  std::size_t round_count{0};  // The number of rounds.
};

//______________________________________________________________________________________
// Return the ratios of `round_count` rounds around `ratio`, spread by up to `spread` to both sides, with every tenth
// round disturbed, as a busy machine does it.
PairedLogRatios make_ratios(const Rounds& rounds) {
  const auto [ratio, spread, round_count] = rounds;
  PairedLogRatios ratios{};
  for (std::size_t round = 0; round < round_count; ++round) {
    const double offset = spread * (static_cast<double>(round % 5) - 2) / 2;
    ratios.add(0, std::log(round % 10 == 9 ? ratio * 1.5 : ratio + offset));
  }
  return ratios;
}

//______________________________________________________________________________________
// Check that a slowdown above the limit is found and that disturbed rounds do not move the estimate.
TEST(GateStatistics, findsASlowdownAboveTheLimit) {
  const auto estimate = estimate_slowdown(make_ratios({.ratio = 1.05, .spread = 0.02, .round_count = 40}));
  EXPECT_NEAR(estimate.slowdown, 0.05, 0.005);
  EXPECT_EQ(judge(estimate, 0.02), Verdict::kOverLimit);
}

//______________________________________________________________________________________
// Check that equal binaries are within the limit.
TEST(GateStatistics, passesEqualBinaries) {
  EXPECT_EQ(judge(estimate_slowdown(make_ratios({.ratio = 1.0, .spread = 0.02, .round_count = 40})), 0.02),
            Verdict::kWithinLimit);
}

//______________________________________________________________________________________
// Check that a wide interval gives no verdict, whatever the estimate says.
TEST(GateStatistics, refusesAVerdictOnNoisyRounds) {
  EXPECT_EQ(judge(estimate_slowdown(make_ratios({.ratio = 1.0, .spread = 0.4, .round_count = 10})), 0.02),
            Verdict::kImprecise);
}

//______________________________________________________________________________________
// Check that every candidate binary counts the same, although one has more rounds.
TEST(GateStatistics, weighsEveryBinaryTheSame) {
  PairedLogRatios ratios{};
  for (std::size_t round = 0; round < 30; ++round) {
    ratios.add(round < 20 ? 0 : 1, std::log(round < 20 ? 1.0 : 1.1));
  }
  EXPECT_NEAR(estimate_slowdown(ratios).slowdown, std::sqrt(1.1) - 1, 1e-9);
}

//______________________________________________________________________________________
// Check that half the half width needs four times the rounds, plus the margin.
TEST(GateStatistics, plansRoundsBySquareOfTheHalfWidth) {
  EXPECT_EQ(dse::gate::plan_round_count(10, {.half_width = 0.02, .limit = 0.02}), 60);
}

//______________________________________________________________________________________
// Check that a query without a verdict gets at least ten more rounds and never more than the cap.
TEST(GateStatistics, extendsTheRoundsUpToTheCap) {
  EXPECT_EQ(dse::gate::extend_round_count(20, {.half_width = 0.0101, .limit = 0.02}, 100), 31);
  EXPECT_EQ(dse::gate::extend_round_count(20, {.half_width = 0.001, .limit = 0.02}, 100), 30);
  EXPECT_EQ(dse::gate::extend_round_count(20, {.half_width = 0.1, .limit = 0.02}, 100), 100);
}

}  // namespace
