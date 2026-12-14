// Compare two sets of KPI runs (A = baseline, B = candidate) for the optimization loop in `research/`.
//
// Input: two files with one `metric,value` line per KPI per run, as `kpi_bench` prints them, all runs of one side
// concatenated. Output: per metric the median of A, the median of B, the relative change, and a verdict.
//
// Decision rule (see `research/PROTOCOL.md`; the threshold was 2 % up to experiment 013): a metric counts as
//   "better"  if median(B) is at least 4 % below median(A) AND the slowest B run is faster than the median A run,
//   "worse"   if median(B) is at least 4 % above median(A) AND the fastest B run is slower than the median A run,
//   "same"    otherwise (the difference is within the run-to-run noise of the machine).
// Lower is better for every KPI (all are times).

#include <algorithm>    // std::ranges::sort, std::ranges::min, std::ranges::max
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

  // Below 4 %, a change is treated as noise: comparisons of a binary with itself reached 3.7 %.
  // Evidence: research/experiments/018-decision-rule-false-positives.
  constexpr double kSignificantChange = 0.04;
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

    std::string_view verdict = "same";
    if (relative_change <= -kSignificantChange && std::ranges::max(candidate_values) < baseline_median) {
      verdict = "better";
    } else if (relative_change >= kSignificantChange && std::ranges::min(candidate_values) > baseline_median) {
      verdict = "worse";
    }
    std::cout << metric << ',' << baseline_median << ',' << candidate_median << ',' << relative_change * 100.0 << ','
              << baseline_values.size() << ',' << candidate_values.size() << ',' << verdict << '\n';
  }
  return 0;
}
