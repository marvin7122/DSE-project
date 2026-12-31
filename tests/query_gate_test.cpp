// The command line of bench/query_gate.cpp with limits of its own per query. The tool is run as a process: it holds
// its parts to itself, so its behaviour is what it reads and prints.

#include <gtest/gtest.h>

#include <cstddef>      // std::size_t
#include <cstdlib>      // std::system
#include <filesystem>   // std::filesystem::path, std::filesystem::create_directories, std::filesystem::remove_all
#include <format>       // std::format
#include <fstream>      // std::ifstream, std::ofstream
#include <iterator>     // std::istreambuf_iterator
#include <string>       // std::string
#include <string_view>  // std::string_view

namespace {

// Represents a directory with the files of one run of the tool, removed with the object.
class GateDirectory {
 public:
  //______________________________________________________________________________________
  // Create an empty directory for the test `name`.
  explicit GateDirectory(std::string_view name)
      : path_{std::filesystem::path{testing::TempDir()} / std::format("query_gate_{}", name)} {
    std::filesystem::remove_all(path_);
    std::filesystem::create_directories(path_);
  }

  GateDirectory(const GateDirectory&) = delete;
  GateDirectory& operator=(const GateDirectory&) = delete;
  GateDirectory(GateDirectory&&) = delete;
  GateDirectory& operator=(GateDirectory&&) = delete;

  //______________________________________________________________________________________
  // Remove the directory.
  ~GateDirectory() { std::filesystem::remove_all(path_); }

  //______________________________________________________________________________________
  // Write `text` into the file `name`.
  void write(std::string_view name, std::string_view text) const { std::ofstream{path_ / name} << text; }

  //______________________________________________________________________________________
  // Run the tool with `arguments` in the directory; return whether it succeeded, and keep what it prints.
  [[nodiscard]] bool run(std::string_view arguments) {
    const std::string command =
        std::format("cd '{}' && '{}' {} > output 2> errors", path_.string(), DSE_QUERY_GATE_PATH, arguments);
    // The command holds only the paths of the test and the arguments that the tests write.
    // NOLINTNEXTLINE(bugprone-command-processor)
    const bool succeeded = std::system(command.c_str()) == 0;
    std::ifstream output{path_ / "output"};
    output_.assign(std::istreambuf_iterator<char>{output}, std::istreambuf_iterator<char>{});
    return succeeded;
  }

  //______________________________________________________________________________________
  // Return what the last run printed.
  [[nodiscard]] const std::string& output() const { return output_; }

 private:
  std::filesystem::path path_;
  std::string output_{};
};

//______________________________________________________________________________________
// Write the rounds of the query `q` with 1 thread, whose two binaries are equal: the times spread by 20 % from round
// to round, the cycles do not.
void write_rounds_with_noisy_times(const GateDirectory& directory) {
  std::string times{"threads,query,round,binary,execution,microseconds\n"};
  std::string cycles{"threads,query,round,binary,cycles\n"};
  for (std::size_t round = 1; round <= 20; ++round) {
    for (const std::string_view binary : {"baseline", "control"}) {
      const bool is_slow = binary == "control" ? round % 2 == 0 : round % 3 == 0;
      for (std::size_t execution = 1; execution <= 3; ++execution) {
        times += std::format("1,q,{},{},{},{}\n", round, binary, execution, is_slow ? 1200 : 1000);
      }
      cycles += std::format("1,q,{},{},{}\n", round, binary, 5000);
    }
  }
  directory.write("times.csv", times);
  directory.write("cycles.csv", cycles);
}

constexpr std::string_view kPlan = "plan times.csv cycles.csv baseline control 100 400";

//______________________________________________________________________________________
// Check that noisy times without a rule of their own leave the query to the cycles.
TEST(QueryGate, judgesNoisyTimesByCyclesWithoutARuleOfTheirOwn) {
  GateDirectory directory{"without_rule"};
  write_rounds_with_noisy_times(directory);
  ASSERT_TRUE(directory.run(kPlan));
  EXPECT_EQ(directory.output(), "threads,query,rounds,executions,measure\n1,q,20,3,cycles\n");
}

//______________________________________________________________________________________
// Check that a query of time only takes its own limit, never the cycles, and more rounds than one with quiet times.
TEST(QueryGate, keepsAQueryOfTimeOnlyToItsTimes) {
  GateDirectory directory{"time_only"};
  write_rounds_with_noisy_times(directory);
  directory.write("limits.csv", "threads,query,limit,judged by\n1,q,0.05,time-only\n");
  ASSERT_TRUE(directory.run(std::format("{} limits.csv", kPlan)));
  EXPECT_TRUE(directory.output().ends_with(",3,time-only,0.05\n")) << directory.output();
  EXPECT_FALSE(directory.output().contains("1,q,20,")) << directory.output();

  const std::string_view header = "threads,query,rounds,executions,measure\n";
  directory.write("plan.csv", std::format("{}1,q,20,3,time-only,0.05\n", header));
  EXPECT_FALSE(directory.run("judge times.csv cycles.csv plan.csv baseline control"));
  EXPECT_TRUE(directory.output().contains("IMPRECISE")) << directory.output();
  directory.write("plan.csv", std::format("{}1,q,20,3,time,0.05\n", header));
  EXPECT_TRUE(directory.run("judge times.csv cycles.csv plan.csv baseline control")) << directory.output();
}

//______________________________________________________________________________________
// Check that a limit of its own decides how many rounds the same data asks for.
TEST(QueryGate, plansTheRoundsFromTheLimitOfTheQuery) {
  GateDirectory directory{"wide_limit"};
  write_rounds_with_noisy_times(directory);
  directory.write("limits.csv", "threads,query,limit,judged by\n1,q,0.5,time-only\n");
  ASSERT_TRUE(directory.run(std::format("{} limits.csv", kPlan)));
  EXPECT_EQ(directory.output(), "threads,query,rounds,executions,measure\n1,q,20,3,time-only,0.5\n");
}

//______________________________________________________________________________________
// Check that a limits file that names no known measure, or no limit above 0, is refused.
TEST(QueryGate, refusesBadLimits) {
  GateDirectory directory{"bad_limits"};
  write_rounds_with_noisy_times(directory);
  for (const std::string_view line : {"1,q,0.05,cycles", "1,q,0,time-only", "1,q,0.05"}) {
    directory.write("limits.csv", std::format("threads,query,limit,judged by\n{}\n", line));
    EXPECT_FALSE(directory.run(std::format("{} limits.csv", kPlan))) << line;
  }
}

}  // namespace
