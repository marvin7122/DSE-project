// Judge the per-query times that `research/run_gate.sh` measures (`research/PROTOCOL.md`, "Per-query gate").
//
//   query_gate plan  <times> <cycles> <baseline> <control> <rounds with 1 thread> <rounds with more threads> [limits]
//       Print the plan of the gate: per query the rounds that its spread asks for, and what judges it. The two last
//       numbers are the most rounds that the budget allows; `limits` gives queries limits of their own.
//   query_gate more  <times> <cycles> <plan> <cap with 1 thread> <cap with more> <baseline> <candidate>...
//       Print the plan with more rounds for every query that has no verdict yet.
//   query_gate judge <times> <cycles> <plan> <baseline> <candidate>...
//       Print the verdict per query; exit with 1 unless every query is within its limit. Several candidates are code
//       layouts of one source.
//   query_gate prove <times> <cycles> <plan> <trials> <cap with 1 thread> <cap with more> <baseline> <candidate>...
//       Draw the planned number of rounds from the measured ones `trials` times and count how often the gate objects.
//   query_gate summary <times> <baseline> <binary>...
//       Print per query and binary the median over the rounds and the trimmed mean of the paired change against the
//       baseline, and per thread count the ratio of the summed times.
//
// `times` holds lines `threads,query,round,binary,execution,microseconds`, `cycles` lines
// `threads,query,round,binary,cycles`, `plan` lines `threads,query,rounds,executions,measure[,limit]`, `limits` lines
// `threads,query,limit,judged by` with `time-or-cycles` or `time-only`. A limit is the largest allowed slowdown, 0.05
// for 5 %; without one, 0.02 with 1 thread and 0.03 with more. A query that is judged by `time-only` never takes its
// cycles, which hold the start of the process too and so shrink the change of a short query.

#include <algorithm>    // std::ranges::sort
#include <cassert>      // assert
#include <charconv>     // std::from_chars
#include <cmath>        // std::log
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint8_t
#include <exception>    // std::exception
#include <expected>     // std::expected, std::unexpected
#include <format>       // std::format
#include <fstream>      // std::ifstream
#include <iostream>     // std::cout, std::cerr
#include <map>          // std::map
#include <optional>     // std::optional
#include <random>       // std::mt19937_64, std::uniform_int_distribution
#include <ranges>       // std::views::drop, std::views::split, std::ranges::to
#include <span>         // std::span
#include <string>       // std::string, std::getline
#include <string_view>  // std::string_view
#include <utility>      // std::move, std::pair
#include <vector>       // std::vector

#include "gate_statistics.h"  // dse::gate

namespace {

using dse::gate::Estimate;
using dse::gate::PairedLogRatios;
using dse::gate::Verdict;

// Represents what a query is judged by.
enum class Measure : std::uint8_t {
  kTime,      // The median time of the executions of a start.
  kCycles,    // The processor cycles of the whole start, over all threads.
  kTimeOnly,  // The time, and never the cycles.
};

// Represents the rule of a query that has one of its own.
struct OwnRule {
  double limit{0};           // The largest allowed slowdown.
  bool is_time_only{false};  // Whether the cycles may never judge the query.
};

// Represents one query at one number of threads.
struct QueryKey {
  std::size_t threads{1};  // The threads that DuckDB may use.
  std::string query{};     // The name of the query.

  auto operator<=>(const QueryKey&) const = default;
};

// Represents the values of one round of one query: per binary the executions of its start, or its cycles.
using Round = std::map<std::string, std::vector<double>>;

// Represents the rounds of every query, `[key][round number]`.
using Measurements = std::map<QueryKey, std::map<std::size_t, Round>>;

// Represents how the gate measures and judges one query.
struct QueryPlan {
  std::size_t rounds{0};              // The number of pairs of starts.
  std::size_t executions{0};          // The counted executions of each start.
  Measure measure{Measure::kTime};    // What judges the query first.
  std::optional<double> own_limit{};  // The largest allowed slowdown, if it is not that of the number of threads.
};

// Represents the most rounds that a query may get, which the time budget of the gate sets.
struct RoundCaps {
  std::size_t single_thread{0};
  std::size_t many_threads{0};

  //______________________________________________________________________________________
  // Return the cap of a query with `threads` threads.
  [[nodiscard]] std::size_t get(std::size_t threads) const { return threads == 1 ? single_thread : many_threads; }
};

// Represents the two binaries of a pilot, which holds the same bytes twice.
struct Pilot {
  std::string baseline{};
  std::string control{};
};

// Represents how many fields a line of a table may have.
struct FieldCount {
  std::size_t fewest{0};
  std::size_t most{0};
};

// Represents both kinds of values of a measurement.
struct Samples {
  Measurements times{};
  Measurements cycles{};
};

//______________________________________________________________________________________
// Return the largest allowed slowdown of a query with `threads` threads that has no limit of its own.
double get_default_limit(std::size_t threads) {
  assert(threads > 0 && "get_default_limit() got a query without threads.");
  return threads == 1 ? 0.02 : 0.03;
}

//______________________________________________________________________________________
// Return the number that `text` spells, or a message that names the text.
template <typename Number>
std::expected<Number, std::string> parse_number(std::string_view text) {
  Number number{};
  const auto [end, error] = std::from_chars(text.begin(), text.end(), number);
  if (error != std::errc{} || end != text.end()) {
    return std::unexpected{std::format("not a number: '{}'", text)};
  }
  return number;
}

//______________________________________________________________________________________
// Return the fields of every line of the file `path` after its header line, each with as many fields as `fields` says.
std::expected<std::vector<std::vector<std::string>>, std::string> read_table(const std::string& path,
                                                                             const FieldCount& field_count) {
  std::ifstream input{path};
  if (!input) {
    return std::unexpected{std::format("cannot read '{}'", path)};
  }
  std::vector<std::vector<std::string>> table{};
  std::string line{};
  std::getline(input, line);  // The header.
  while (std::getline(input, line)) {
    std::vector<std::string> fields = line | std::views::split(',') | std::ranges::to<std::vector<std::string>>();
    if (fields.size() < field_count.fewest || fields.size() > field_count.most) {
      return std::unexpected{
          std::format("'{}': {} to {} fields expected in '{}'", path, field_count.fewest, field_count.most, line)};
    }
    table.push_back(std::move(fields));
  }
  return table;
}

//______________________________________________________________________________________
// Return the values of the file `path`, whose lines have `field_count` fields, the last of which is the value.
std::expected<Measurements, std::string> read_measurements(const std::string& path, std::size_t field_count) {
  const auto table = read_table(path, {.fewest = field_count, .most = field_count});
  if (!table) {
    return std::unexpected{table.error()};
  }
  Measurements measurements{};
  for (const std::vector<std::string>& fields : *table) {
    const auto threads = parse_number<std::size_t>(fields.at(0));
    const auto round = parse_number<std::size_t>(fields.at(2));
    const auto value = parse_number<double>(fields.back());
    if (!threads || !round || !value || *threads == 0 || *value <= 0) {
      return std::unexpected{std::format("'{}': a line of query {} holds no positive values", path, fields.at(1))};
    }
    measurements[QueryKey{.threads = *threads, .query = fields.at(1)}][*round][fields.at(3)].push_back(*value);
  }
  return measurements;
}

//______________________________________________________________________________________
// Return the times and the cycles of the two files.
std::expected<Samples, std::string> read_samples(const std::string& times_path, const std::string& cycles_path) {
  auto times = read_measurements(times_path, 6);
  if (!times) {
    return std::unexpected{times.error()};
  }
  auto cycles = read_measurements(cycles_path, 5);
  if (!cycles) {
    return std::unexpected{cycles.error()};
  }
  return Samples{.times = *std::move(times), .cycles = *std::move(cycles)};
}

//______________________________________________________________________________________
// Return the word for `measure`.
std::string_view describe(Measure measure) {
  if (measure == Measure::kTime) {
    return "time";
  }
  return measure == Measure::kCycles ? "cycles" : "time-only";
}

//______________________________________________________________________________________
// Return the measure that `word` names, if it names one.
std::optional<Measure> parse_measure(std::string_view word) {
  for (const Measure measure : {Measure::kTime, Measure::kCycles, Measure::kTimeOnly}) {
    if (word == describe(measure)) {
      return measure;
    }
  }
  return std::nullopt;
}

//______________________________________________________________________________________
// Return the limit that `text` spells: a slowdown above 0.
std::expected<double, std::string> parse_limit(std::string_view text) {
  const auto limit = parse_number<double>(text);
  if (!limit || !(*limit > 0)) {
    return std::unexpected{std::format("not a limit above 0: '{}'", text)};
  }
  return *limit;
}

//______________________________________________________________________________________
// Return the limits of the file `path`.
std::expected<std::map<QueryKey, OwnRule>, std::string> read_limits(const std::string& path) {
  const auto table = read_table(path, {.fewest = 4, .most = 4});
  if (!table) {
    return std::unexpected{table.error()};
  }
  std::map<QueryKey, OwnRule> limits{};
  for (const std::vector<std::string>& fields : *table) {
    const auto threads = parse_number<std::size_t>(fields.at(0));
    const auto limit = parse_limit(fields.at(2));
    if (!threads || !limit || (fields.at(3) != "time-only" && fields.at(3) != "time-or-cycles")) {
      return std::unexpected{std::format("'{}': a bad line for query {}", path, fields.at(1))};
    }
    limits[QueryKey{.threads = *threads, .query = fields.at(1)}] =
        OwnRule{.limit = *limit, .is_time_only = fields.at(3) == "time-only"};
  }
  return limits;
}

//______________________________________________________________________________________
// Return the plan of the file `path`.
std::expected<std::map<QueryKey, QueryPlan>, std::string> read_plan(const std::string& path) {
  const auto table = read_table(path, {.fewest = 5, .most = 6});
  if (!table) {
    return std::unexpected{table.error()};
  }
  std::map<QueryKey, QueryPlan> plan{};
  for (const std::vector<std::string>& fields : *table) {
    const auto threads = parse_number<std::size_t>(fields.at(0));
    const auto rounds = parse_number<std::size_t>(fields.at(2));
    const auto executions = parse_number<std::size_t>(fields.at(3));
    const std::optional<Measure> measure = parse_measure(fields.at(4));
    if (!threads || !rounds || !executions || !measure) {
      return std::unexpected{std::format("'{}': a bad line for query {}", path, fields.at(1))};
    }
    QueryPlan query_plan{.rounds = *rounds, .executions = *executions, .measure = *measure, .own_limit = std::nullopt};
    if (fields.size() == 6) {
      const auto limit = parse_limit(fields.at(5));
      if (!limit) {
        return std::unexpected{limit.error()};
      }
      query_plan.own_limit = *limit;
    }
    plan[QueryKey{.threads = *threads, .query = fields.at(1)}] = query_plan;
  }
  return plan;
}

//______________________________________________________________________________________
// Return the line of the plan for `key`.
std::string format_plan_line(const QueryKey& key, const QueryPlan& query_plan) {
  return std::format("{},{},{},{},{}{}\n", key.threads, key.query, query_plan.rounds, query_plan.executions,
                     describe(query_plan.measure),
                     query_plan.own_limit ? std::format(",{}", *query_plan.own_limit) : std::string{});
}

//______________________________________________________________________________________
// Return the median of `values`. Requires: `values` is not empty.
double compute_median(std::vector<double> values) {
  assert(!values.empty() && "compute_median() got no values.");
  std::ranges::sort(values);
  const std::size_t middle = values.size() / 2;
  return values.size() % 2 == 1 ? values[middle] : (values[middle - 1] + values[middle]) / 2;
}

// Represents the log ratio of one round and the candidate that it belongs to.
struct RoundRatio {
  std::size_t candidate_index{0};
  double log_ratio{0};
};

//______________________________________________________________________________________
// Return the log ratios of all rounds of `rounds` that hold the baseline and one of the `candidates`.
std::vector<RoundRatio> pair_rounds(const std::map<std::size_t, Round>& rounds, const std::string& baseline,
                                    std::span<const std::string> candidates) {
  std::vector<RoundRatio> ratios{};
  for (const auto& [round_number, round] : rounds) {
    const auto baseline_values = round.find(baseline);
    for (std::size_t candidate_index = 0; candidate_index < candidates.size(); ++candidate_index) {
      const auto candidate_values = round.find(candidates[candidate_index]);
      if (baseline_values != round.end() && candidate_values != round.end()) {
        ratios.push_back(RoundRatio{
            .candidate_index = candidate_index,
            .log_ratio = std::log(compute_median(candidate_values->second) / compute_median(baseline_values->second))});
      }
    }
  }
  return ratios;
}

//______________________________________________________________________________________
// Return `ratios` grouped by candidate.
PairedLogRatios group(std::span<const RoundRatio> ratios) {
  PairedLogRatios grouped{};
  for (const RoundRatio& ratio : ratios) {
    grouped.add(ratio.candidate_index, ratio.log_ratio);
  }
  return grouped;
}

// Represents the rounds of one query as the two measures see them.
struct QueryRatios {
  std::vector<RoundRatio> time{};
  std::vector<RoundRatio> cycles{};
};

// Represents the outcome of the gate for one query.
struct Judgement {
  Measure measure{Measure::kTime};  // What judged the query in the end.
  Estimate estimate{};
  Verdict verdict{Verdict::kImprecise};
};

//______________________________________________________________________________________
// Judge one query by the measure of its plan; if the time is too noisy for a verdict, the cycles decide.
Judgement judge_query(const QueryRatios& ratios, Measure planned_measure, double limit) {
  if (planned_measure != Measure::kCycles) {
    const Estimate estimate = dse::gate::estimate_slowdown(group(ratios.time));
    const Verdict verdict = dse::gate::judge(estimate, limit);
    if (verdict != Verdict::kImprecise || planned_measure == Measure::kTimeOnly) {
      return Judgement{.measure = planned_measure, .estimate = estimate, .verdict = verdict};
    }
  }
  const Estimate estimate = dse::gate::estimate_slowdown(group(ratios.cycles));
  return Judgement{.measure = Measure::kCycles, .estimate = estimate, .verdict = dse::gate::judge(estimate, limit)};
}

//______________________________________________________________________________________
// Return the word for `verdict`.
std::string_view describe(Verdict verdict) {
  if (verdict == Verdict::kWithinLimit) {
    return "within";
  }
  return verdict == Verdict::kOverLimit ? "OVER" : "IMPRECISE";
}

//______________________________________________________________________________________
// Print the plan that the pilot rounds of `baseline` against `control` ask for.
int print_plan(const Samples& samples, const Pilot& pilot, const RoundCaps& caps,
               const std::map<QueryKey, OwnRule>& own_limits) {
  constexpr std::size_t kFewestRounds = 20;
  const std::vector<std::string> candidates{pilot.control};
  std::cout << "threads,query,rounds,executions,measure\n";
  for (const auto& [key, rounds] : samples.times) {
    const std::size_t most_rounds = caps.get(key.threads);
    const auto own_limit = own_limits.find(key);
    const double limit = own_limit == own_limits.end() ? get_default_limit(key.threads) : own_limit->second.limit;
    const bool is_time_only = own_limit != own_limits.end() && own_limit->second.is_time_only;
    const auto needed = [&](const Measurements& measurements) {
      const std::vector<RoundRatio> ratios = pair_rounds(measurements.at(key), pilot.baseline, candidates);
      const Estimate estimate = dse::gate::estimate_slowdown(group(ratios));
      return dse::gate::plan_round_count(ratios.size(), {.half_width = estimate.get_half_width(), .limit = limit});
    };
    const std::size_t time_rounds = needed(samples.times);
    const std::size_t cycle_rounds = needed(samples.cycles);
    const bool by_time = is_time_only || time_rounds <= most_rounds || cycle_rounds > most_rounds;
    const std::size_t planned = std::min(most_rounds, std::max(kFewestRounds, by_time ? time_rounds : cycle_rounds));
    Measure measure = by_time ? Measure::kTime : Measure::kCycles;
    if (is_time_only) {
      measure = Measure::kTimeOnly;
    }
    std::cout << format_plan_line(
        key,
        QueryPlan{.rounds = planned,
                  .executions = rounds.begin()->second.at(pilot.baseline).size(),
                  .measure = measure,
                  .own_limit = own_limit == own_limits.end() ? std::nullopt : std::optional{own_limit->second.limit}});
    std::cerr << std::format(
        "{} threads {}: rounds for time {}, for cycles {}{}\n", key.threads, key.query, time_rounds, cycle_rounds,
        time_rounds > most_rounds && (is_time_only || cycle_rounds > most_rounds) ? "  BEYOND THE BUDGET" : "");
  }
  return 0;
}

//______________________________________________________________________________________
// Print the verdict on every query of the plan; return 0 only if all are within their limits.
int print_verdicts(const Samples& samples, const std::map<QueryKey, QueryPlan>& plan, const std::string& baseline,
                   std::span<const std::string> candidates) {
  std::size_t objections = 0;
  std::cout << "threads query measure rounds slowdown lower upper limit verdict\n";
  for (const auto& [key, query_plan] : plan) {
    const auto time_rounds = samples.times.find(key);
    const auto cycle_rounds = samples.cycles.find(key);
    if (time_rounds == samples.times.end() || cycle_rounds == samples.cycles.end()) {
      std::cout << std::format("{} {} - 0 - - - - MISSING\n", key.threads, key.query);
      ++objections;
      continue;
    }
    const QueryRatios ratios{.time = pair_rounds(time_rounds->second, baseline, candidates),
                             .cycles = pair_rounds(cycle_rounds->second, baseline, candidates)};
    if (ratios.time.size() < query_plan.rounds || ratios.cycles.size() < query_plan.rounds) {
      std::cout << std::format("{} {} - {} - - - - TOO FEW ROUNDS\n", key.threads, key.query, ratios.time.size());
      ++objections;
      continue;
    }
    const double limit = query_plan.own_limit.value_or(get_default_limit(key.threads));
    const Judgement judgement = judge_query(ratios, query_plan.measure, limit);
    objections += judgement.verdict == Verdict::kWithinLimit ? 0U : 1U;
    std::cout << std::format("{} {} {} {} {:+.2f}% {:+.2f}% {:+.2f}% {:.0f}% {}\n", key.threads, key.query,
                             describe(judgement.measure), ratios.time.size(), 100 * judgement.estimate.slowdown,
                             100 * judgement.estimate.lower, 100 * judgement.estimate.upper, 100 * limit,
                             describe(judgement.verdict));
  }
  std::cout << std::format("objections: {} of {}\n", objections, plan.size());
  return objections == 0 ? 0 : 1;
}

//______________________________________________________________________________________
// Return the rounds that a query without a verdict after `ratios` gets, at most `most_rounds`.
std::size_t extend_rounds(const QueryRatios& ratios, const QueryPlan& query_plan, double limit,
                          std::size_t most_rounds) {
  double half_width = dse::gate::estimate_slowdown(group(ratios.time)).get_half_width();
  if (query_plan.measure != Measure::kTimeOnly) {
    half_width = std::min(half_width, dse::gate::estimate_slowdown(group(ratios.cycles)).get_half_width());
  }
  return dse::gate::extend_round_count(ratios.time.size(), {.half_width = half_width, .limit = limit}, most_rounds);
}

//______________________________________________________________________________________
// Print `plan` with more rounds for every query that has no verdict and has not reached its cap, so that the
// measurement goes on for these.
int print_extended_plan(const Samples& samples, std::map<QueryKey, QueryPlan> plan, const RoundCaps& caps,
                        const std::string& baseline, std::span<const std::string> candidates) {
  std::cout << "threads,query,rounds,executions,measure\n";
  for (auto& [key, query_plan] : plan) {
    const QueryRatios ratios{.time = pair_rounds(samples.times.at(key), baseline, candidates),
                             .cycles = pair_rounds(samples.cycles.at(key), baseline, candidates)};
    const double limit = query_plan.own_limit.value_or(get_default_limit(key.threads));
    if (judge_query(ratios, query_plan.measure, limit).verdict == Verdict::kImprecise) {
      query_plan.rounds = std::max(query_plan.rounds, extend_rounds(ratios, query_plan, limit, caps.get(key.threads)));
    }
    std::cout << format_plan_line(key, query_plan);
  }
  return 0;
}

//______________________________________________________________________________________
// Append to `drawn` rounds of `ratios` with replacement until it holds `count`, the same rounds for both measures.
void draw_rounds(const QueryRatios& ratios, std::size_t count, std::mt19937_64& generator, QueryRatios& drawn) {
  assert(!ratios.time.empty() && ratios.time.size() == ratios.cycles.size() &&
         "draw_rounds() needs the time and the cycles of the same rounds.");
  std::uniform_int_distribution<std::size_t> draw{0, ratios.time.size() - 1};
  while (drawn.time.size() < count) {
    const std::size_t round = draw(generator);
    drawn.time.push_back(ratios.time[round]);
    drawn.cycles.push_back(ratios.cycles[round]);
  }
}

//______________________________________________________________________________________
// Return the verdict of one whole gate run on rounds drawn from `all`: the planned rounds, then more for as long as
// there is no verdict and the cap is not reached.
Verdict draw_verdict(const QueryRatios& all, const QueryPlan& query_plan, double limit, std::size_t most_rounds,
                     std::mt19937_64& generator) {
  QueryRatios drawn{};
  std::size_t round_count = query_plan.rounds;
  while (true) {
    draw_rounds(all, round_count, generator, drawn);
    const Verdict verdict = judge_query(drawn, query_plan.measure, limit).verdict;
    if (verdict != Verdict::kImprecise || round_count >= most_rounds) {
      return verdict;
    }
    round_count = extend_rounds(drawn, query_plan, limit, most_rounds);
  }
}

//______________________________________________________________________________________
// Repeat the gate `trials` times on drawn rounds; print how often it objects, per query and at all.
int print_proof(const Samples& samples, const std::map<QueryKey, QueryPlan>& plan, const RoundCaps& caps,
                const std::string& baseline, std::span<const std::string> candidates, std::size_t trials) {
  std::vector<bool> has_objection(trials, false);
  std::mt19937_64 generator{2};
  std::cout << "threads query planned_rounds slowdown_of_all_rounds share_over share_imprecise\n";
  for (const auto& [key, query_plan] : plan) {
    const QueryRatios all{.time = pair_rounds(samples.times.at(key), baseline, candidates),
                          .cycles = pair_rounds(samples.cycles.at(key), baseline, candidates)};
    const double limit = query_plan.own_limit.value_or(get_default_limit(key.threads));
    std::size_t over = 0;
    std::size_t imprecise = 0;
    for (std::size_t trial = 0; trial < trials; ++trial) {
      const Verdict verdict = draw_verdict(all, query_plan, limit, caps.get(key.threads), generator);
      over += verdict == Verdict::kOverLimit ? 1U : 0U;
      imprecise += verdict == Verdict::kImprecise ? 1U : 0U;
      if (verdict != Verdict::kWithinLimit) {
        has_objection[trial] = true;
      }
    }
    const Estimate truth =
        dse::gate::estimate_slowdown(group(query_plan.measure == Measure::kCycles ? all.cycles : all.time));
    std::cout << std::format("{} {} {} {:+.2f}% {:.3f} {:.3f}\n", key.threads, key.query, query_plan.rounds,
                             100 * truth.slowdown, static_cast<double>(over) / static_cast<double>(trials),
                             static_cast<double>(imprecise) / static_cast<double>(trials));
  }
  const auto objected = std::ranges::count(has_objection, true);
  std::cout << std::format("evaluations with an objection anywhere: {:.3f}\n",
                           static_cast<double>(objected) / static_cast<double>(trials));
  return 0;
}

//______________________________________________________________________________________
// Print per query and binary the median over the rounds of the median time of a start with the paired change against
// the baseline, and per thread count the median over the complete rounds of the ratio of the summed times.
int print_summary(const Measurements& times, const std::string& baseline, std::span<const std::string> binaries) {
  std::map<std::pair<std::size_t, std::string>, std::map<std::size_t, std::pair<double, std::size_t>>> sums{};
  std::map<std::size_t, std::size_t> query_counts{};
  std::cout << "threads query binary rounds median_microseconds change_against_baseline\n";
  for (const auto& [key, rounds] : times) {
    ++query_counts[key.threads];
    std::map<std::string, std::vector<double>> medians{};
    for (const auto& [round_number, round] : rounds) {
      for (const auto& [binary, values] : round) {
        medians[binary].push_back(compute_median(values));
        auto& [sum, count] = sums[{key.threads, binary}][round_number];
        sum += medians[binary].back();
        ++count;
      }
    }
    for (const auto& [binary, values] : medians) {
      const std::vector<std::string> candidates{binary};
      const std::vector<RoundRatio> ratios = pair_rounds(rounds, baseline, candidates);
      const double slowdown = ratios.empty() ? 0.0 : dse::gate::estimate_slowdown(group(ratios)).slowdown;
      std::cout << std::format("{} {} {} {} {:.1f} {:+.2f}%\n", key.threads, key.query, binary, values.size(),
                               compute_median(values), 100 * slowdown);
    }
  }
  for (const auto& [threads, query_count] : query_counts) {
    for (const std::string& binary : binaries) {
      std::vector<double> ratios{};
      for (const auto& [round_number, sum] : sums[{threads, binary}]) {
        const auto baseline_sum = sums[{threads, baseline}].find(round_number);
        if (sum.second == query_count && baseline_sum != sums[{threads, baseline}].end() &&
            baseline_sum->second.second == query_count) {
          ratios.push_back(sum.first / baseline_sum->second.first);
        }
      }
      if (!ratios.empty()) {
        std::cout << std::format("total {} threads {}: {:.4f} over {} rounds\n", threads, binary,
                                 compute_median(ratios), ratios.size());
      }
    }
  }
  return 0;
}

//______________________________________________________________________________________
// Return the caps that the two texts spell.
std::expected<RoundCaps, std::string> parse_caps(std::string_view single_thread, std::string_view many_threads) {
  const auto single_thread_cap = parse_number<std::size_t>(single_thread);
  const auto many_threads_cap = parse_number<std::size_t>(many_threads);
  if (!single_thread_cap || !many_threads_cap) {
    return std::unexpected{std::format("not two round caps: '{}' '{}'", single_thread, many_threads)};
  }
  return RoundCaps{.single_thread = *single_thread_cap, .many_threads = *many_threads_cap};
}

//______________________________________________________________________________________
// Run the command `plan` of `arguments` on the pilot's `samples`. Requires: 7 arguments, or 8 with a limits file.
std::expected<int, std::string> run_plan(const Samples& samples, std::span<const std::string> arguments) {
  assert((arguments.size() == 7 || arguments.size() == 8) && "run_plan() needs 7 or 8 arguments.");
  const auto caps = parse_caps(arguments[5], arguments[6]);
  if (!caps) {
    return std::unexpected{caps.error()};
  }
  std::map<QueryKey, OwnRule> own_limits{};
  if (arguments.size() == 8) {
    auto limits = read_limits(arguments[7]);
    if (!limits) {
      return std::unexpected{limits.error()};
    }
    own_limits = *std::move(limits);
  }
  return print_plan(samples, Pilot{.baseline = arguments[3], .control = arguments[4]}, *caps, own_limits);
}

//______________________________________________________________________________________
// Run the command of `arguments`; return its exit code, or a message about what is wrong.
std::expected<int, std::string> run(std::span<const std::string> arguments) {
  const std::string_view usage = "usage: query_gate plan|more|judge|prove|summary <files...>, see bench/query_gate.cpp";
  if (arguments.size() >= 4 && arguments[0] == "summary") {
    const auto times = read_measurements(arguments[1], 6);
    if (!times) {
      return std::unexpected{times.error()};
    }
    return print_summary(*times, arguments[2], arguments.subspan(3));
  }
  if (arguments.size() < 6) {
    return std::unexpected{std::string{usage}};
  }
  const auto samples = read_samples(arguments[1], arguments[2]);
  if (!samples) {
    return std::unexpected{samples.error()};
  }
  if (arguments[0] == "plan" && (arguments.size() == 7 || arguments.size() == 8)) {
    return run_plan(*samples, arguments);
  }
  const auto plan = read_plan(arguments[3]);
  if (!plan) {
    return std::unexpected{plan.error()};
  }
  if (arguments[0] == "judge") {
    return print_verdicts(*samples, *plan, arguments[4], arguments.subspan(5));
  }
  if (arguments[0] == "more" && arguments.size() >= 8) {
    const auto caps = parse_caps(arguments[4], arguments[5]);
    if (!caps) {
      return std::unexpected{caps.error()};
    }
    return print_extended_plan(*samples, *plan, *caps, arguments[6], arguments.subspan(7));
  }
  if (arguments[0] == "prove" && arguments.size() >= 9) {
    const auto trials = parse_number<std::size_t>(arguments[4]);
    const auto caps = parse_caps(arguments[5], arguments[6]);
    if (!trials || *trials == 0 || !caps) {
      return std::unexpected{std::string{usage}};
    }
    return print_proof(*samples, *plan, *caps, arguments[7], arguments.subspan(8), *trials);
  }
  return std::unexpected{std::string{usage}};
}

}  // namespace

//______________________________________________________________________________________
// Run one command; return 2 and say why if the arguments or the files are wrong.
int main(int argc, char* argv[]) {
  // `argv` is the C interface of `main`; it is converted to strings once, here.
  const auto arguments = std::span{argv, static_cast<std::size_t>(argc)} | std::views::drop(1) |
                         std::ranges::to<std::vector<std::string>>();
  try {
    const std::expected<int, std::string> outcome = run(arguments);
    if (outcome) {
      return *outcome;
    }
    std::cerr << outcome.error() << '\n';
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
  } catch (...) {
    std::cerr << "unknown error\n";
  }
  return 2;
}
