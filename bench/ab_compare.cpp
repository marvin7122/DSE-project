// Compare two sets of KPI runs (A = baseline, B = candidate) for the optimization loop in `research/`.
//
// Input: two files with one `metric,value` line per KPI per run, as `kpi_bench` prints them, all runs of one side
// concatenated. Output: per metric the median of A, the median of B, the relative change, and a verdict.
//
// Decision rule (see `research/PROTOCOL.md`): every run of B is compared with every run of A. B is reliably faster if
// it loses at most 7 of 81 such pairs and its median is lower, reliably slower in the mirrored case. A metric counts as
//   "better"  if B is reliably faster, no matter by how little,
//   "worse"   if B is reliably slower and its median is at least 4 % higher,
//   "slower"  if B is reliably slower by less than 4 %, which is reported but does not forbid the change,
//   "same"    otherwise (the difference is within the run-to-run noise of the machine).
// The limit of 7 pairs holds for 9 runs per side, the number of the protocol: it is the one-sided rank-sum test at a
// level of 0.1 %. Evidence: research/experiments/025-rule-for-small-gains.
// Lower is better for every KPI (all are times).

#include <algorithm>    // std::ranges::sort, std::ranges::count_if
#include <cstddef>      // std::size_t
#include <fstream>      // std::ifstream
#include <iomanip>      // std::setprecision
#include <iostream>     // std::cout, std::cerr
#include <map>          // std::map
#include <ranges>       // std::views::drop, std::ranges::to
#include <span>         // std::span
#include <string>       // std::string, std::getline, std::stod
#include <string_view>  // std::string_view
#include <vector>       // std::vector

namespace {

// `runs_by_metric[m]` = every value of metric `m`, in file order.
using RunsByMetric = std::map<std::string, std::vector<double>>;

//______________________________________________________________________________________
// Read every `metric,value` line of `input` into `runs_by_metric`, so that both sides can be compared per metric.
void read_runs(std::istream& input, RunsByMetric& runs_by_metric) {
  std::string line{};
  while (std::getline(input, line)) {
    const std::size_t comma_position = line.find(',');
    if (comma_position == std::string::npos) {
      continue;  // Skips empty lines and anything that is not a KPI line.
    }
    runs_by_metric[line.substr(0, comma_position)].push_back(std::stod(line.substr(comma_position + 1)));
  }
}

//______________________________________________________________________________________
// Return the median of `values`; the upper middle value for an even count.
// Requires: `values` is not empty.
double get_median(std::vector<double> values) {
  std::ranges::sort(values);
  return values[values.size() / 2];
}

//______________________________________________________________________________________
// Return whether the runs `fast_values` are reliably faster than the runs `slow_values`: they are the slower one, or
// equal, in at most 7 of 81 pairs.
bool is_reliably_faster(std::span<const double> fast_values, std::span<const double> slow_values) {
  constexpr std::size_t kLostPairLimit = 7;
  constexpr std::size_t kPairCount = 81;  // 9 runs on each side.
  std::size_t lost_pair_count = 0;
  for (const double fast_value : fast_values) {
    lost_pair_count += static_cast<std::size_t>(
        std::ranges::count_if(slow_values, [fast_value](double slow_value) { return fast_value >= slow_value; }));
  }
  return lost_pair_count * kPairCount <= kLostPairLimit * fast_values.size() * slow_values.size();
}

//______________________________________________________________________________________
// Return the verdict of the decision rule on the runs of one metric.
std::string_view decide(std::span<const double> baseline_values, std::span<const double> candidate_values,
                        double relative_change) {
  constexpr double kForbiddenSlowdown = 0.04;  // 4 %: from here on, a slowdown forbids the change.
  if (relative_change < 0 && is_reliably_faster(candidate_values, baseline_values)) {
    return "better";
  }
  if (relative_change > 0 && is_reliably_faster(baseline_values, candidate_values)) {
    return relative_change >= kForbiddenSlowdown ? "worse" : "slower";
  }
  return "same";
}

}  // namespace

//______________________________________________________________________________________
// Print one comparison line per metric; return 2 on wrong usage.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to views once, here.
  const auto file_names = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                          std::ranges::to<std::vector<std::string>>();
  if (file_names.size() != 2) {
    std::cerr << "usage: ab_compare <baseline-kpis.csv> <candidate-kpis.csv>\n";
    return 2;
  }
  std::ifstream baseline_file{file_names.front()};
  std::ifstream candidate_file{file_names.back()};
  RunsByMetric baseline_runs{};
  RunsByMetric candidate_runs{};
  read_runs(baseline_file, baseline_runs);
  read_runs(candidate_file, candidate_runs);

  std::cout << "metric,median_a,median_b,change_percent,runs_a,runs_b,verdict\n" << std::fixed << std::setprecision(3);
  for (const auto& [metric, baseline_values] : baseline_runs) {
    if (!candidate_runs.contains(metric)) {
      std::cout << metric << ",,,,,,missing_in_b\n";
      continue;
    }
    const std::vector<double>& candidate_values = candidate_runs.at(metric);
    const double baseline_median = get_median(baseline_values);
    const double candidate_median = get_median(candidate_values);
    const double relative_change = (candidate_median - baseline_median) / baseline_median;

    const std::string_view verdict = decide(baseline_values, candidate_values, relative_change);
    std::cout << metric << ',' << baseline_median << ',' << candidate_median << ',' << relative_change * 100.0 << ','
              << baseline_values.size() << ',' << candidate_values.size() << ',' << verdict << '\n';
  }
  return 0;
}
