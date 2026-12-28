#include "adaptive_filter_choice.h"  // dse::AdaptiveFilterChoice, dse::ProbePath

#include <gtest/gtest.h>  // TEST

namespace {

using dse::AdaptiveFilterChoice;
using dse::ProbePath;

//______________________________________________________________________________________
// Intent: the first probe, about whose keys nothing is known, searches every key.
TEST(AdaptiveFilterChoice, startsWithoutTheFilters) {
  EXPECT_EQ(AdaptiveFilterChoice{}.get_next_path(), ProbePath::kSearchEveryKey);
}

//______________________________________________________________________________________
// Intent: one key in eight without a match switches to the filters, and fewer misses switch back.
TEST(AdaptiveFilterChoice, switchesInBothDirections) {
  AdaptiveFilterChoice filter_choice{};
  filter_choice.record_probe(2048, 2048 - 256);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kFilterFirst);
  filter_choice.record_probe(2048, 2048 - 255);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kSearchEveryKey);
  filter_choice.record_probe(2048, 0);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kFilterFirst);
  filter_choice.record_probe(2048, 2048);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kSearchEveryKey);
}

//______________________________________________________________________________________
// Intent: a probe without keys tells nothing about misses, so it changes nothing.
TEST(AdaptiveFilterChoice, ignoresAProbeWithoutKeys) {
  AdaptiveFilterChoice filter_choice{};
  filter_choice.record_probe(0, 0);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kSearchEveryKey);
  filter_choice.record_probe(1, 0);
  filter_choice.record_probe(0, 0);
  EXPECT_EQ(filter_choice.get_next_path(), ProbePath::kFilterFirst);
}

}  // namespace
