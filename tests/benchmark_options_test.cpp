#include "benchmark_options.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <string_view>  // std::string_view
#include <vector>       // std::vector

namespace {

using dse::BenchmarkOptions;
using ParseError = dse::BenchmarkOptions::ParseError;

//______________________________________________________________________________________
// Intent: without arguments, the options are the paper's setup.
TEST(BenchmarkOptions, defaultsArePaperSetup) {
  const auto options = BenchmarkOptions::parse({});
  ASSERT_TRUE(options.has_value());
  EXPECT_EQ(options->tuple_count, 7'207'200);
  EXPECT_EQ(options->repetition_count, 5);
}

//______________________________________________________________________________________
// Intent: every flag sets its own field and leaves the others at their defaults.
TEST(BenchmarkOptions, flagsSetTheirFields) {
  const std::vector<std::string_view> arguments{"--tuples", "720", "--probes", "1000", "--seed", "0"};
  const auto options = BenchmarkOptions::parse(arguments);
  ASSERT_TRUE(options.has_value());
  EXPECT_EQ(options->tuple_count, 720);
  EXPECT_EQ(options->probe_count, 1000);
  EXPECT_EQ(options->seed, 0);
  EXPECT_EQ(options->repetition_count, 5);
}

//______________________________________________________________________________________
// Intent: each kind of invalid command line reports its own reason.
TEST(BenchmarkOptions, invalidCommandLinesReportReason) {
  const std::vector<std::string_view> unknown_flag{"--help", "1"};
  const std::vector<std::string_view> missing_value{"--tuples"};
  const std::vector<std::string_view> not_a_number{"--tuples", "12abc"};
  const std::vector<std::string_view> zero_count{"--repetitions", "0"};
  EXPECT_EQ(BenchmarkOptions::parse(unknown_flag).error(), ParseError::kUnknownFlag);
  EXPECT_EQ(BenchmarkOptions::parse(missing_value).error(), ParseError::kMissingValue);
  EXPECT_EQ(BenchmarkOptions::parse(not_a_number).error(), ParseError::kNotANumber);
  EXPECT_EQ(BenchmarkOptions::parse(zero_count).error(), ParseError::kZeroCount);
}

}  // namespace
