#ifndef DSE_BENCHMARK_OPTIONS_H
#define DSE_BENCHMARK_OPTIONS_H

#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint64_t, std::uint8_t
#include <expected>     // std::expected
#include <span>         // std::span
#include <string_view>  // std::string_view

namespace dse {

// Represents the command-line options that every benchmark program accepts. The defaults are the setup of the paper
// (Birler et al., Section 4: hash tables of 720'720 tuples; the last digit of "7207201" in the text is a footnote
// mark), so that a run without options reproduces it.
struct BenchmarkOptions {
  // Represents why `parse` rejected the command line.
  enum class ParseError : std::uint8_t {
    kUnknownFlag,   // An argument is not one of the flags in `kUsage`.
    kMissingValue,  // A flag is the last argument, so its value is missing.
    kNotANumber,    // A value is not a decimal number that fits into 64 bits.
    kZeroCount,     // A count is 0, which leaves nothing to measure.
  };

  // The help text that names every flag and its default.
  static constexpr std::string_view kUsage =
      "options: --tuples N (default 720720)  --probes N (default 4194304)  --repetitions N (default 5)  "
      "--seed N (default 42)";

  std::size_t tuple_count{720'720};                // Build-side tuples; divisible by every multiplicity from 1 to 16.
  std::size_t probe_count{std::size_t{1} << 22U};  // Probe keys per measurement.
  std::size_t repetition_count{5};                 // Repetitions per measurement; the median one is reported.
  std::uint64_t seed{42};  // Seed of all random workload generators, so that runs are reproducible.

  //______________________________________________________________________________________
  // Return the options that `arguments` (the command line without the program name) sets, starting from the defaults,
  // or the first reason the command line is invalid, in argument order.
  [[nodiscard]] static std::expected<BenchmarkOptions, ParseError> parse(std::span<const std::string_view> arguments);
};

}  // namespace dse

#endif  // DSE_BENCHMARK_OPTIONS_H
