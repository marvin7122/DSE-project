#include "benchmark_options.h"

#include <charconv>  // std::from_chars
#include <memory>    // std::to_address
#include <optional>  // std::optional

namespace dse {

namespace {

//______________________________________________________________________________________
// Return the decimal number that all of `text` spells, or `std::nullopt` if `text` is empty, has other characters,
// or does not fit into 64 bits, so that "12abc" is rejected instead of read as 12.
std::optional<std::uint64_t> parse_number(std::string_view text) {
  std::uint64_t parsed_value = 0;
  // `std::from_chars` is the interface that forces raw pointers: it takes a character range `[begin, end)`.
  const char* const text_end = std::to_address(text.end());
  const auto [parse_end, error_code] = std::from_chars(std::to_address(text.begin()), text_end, parsed_value);
  if (error_code != std::errc{} || parse_end != text_end) {
    return std::nullopt;
  }
  return parsed_value;
}

}  // namespace

//______________________________________________________________________________________
std::expected<BenchmarkOptions, BenchmarkOptions::ParseError> BenchmarkOptions::parse(
    std::span<const std::string_view> arguments) {
  BenchmarkOptions options{};

  // Every flag takes exactly one value, so the arguments are consumed in pairs.
  std::span<const std::string_view> remaining_arguments = arguments;
  while (!remaining_arguments.empty()) {
    const std::string_view flag = remaining_arguments.front();
    if (remaining_arguments.size() < 2) {
      return std::unexpected{ParseError::kMissingValue};
    }
    const std::optional<std::uint64_t> value = parse_number(remaining_arguments[1]);
    remaining_arguments = remaining_arguments.subspan(2);

    if (!value.has_value()) {
      return std::unexpected{ParseError::kNotANumber};
    }
    if (flag == "--seed") {
      options.seed = *value;
      continue;
    }
    // Every other flag is a count, and a count of 0 measures nothing.
    if (*value == 0) {
      return std::unexpected{ParseError::kZeroCount};
    }
    if (flag == "--tuples") {
      options.tuple_count = *value;
    } else if (flag == "--probes") {
      options.probe_count = *value;
    } else if (flag == "--repetitions") {
      options.repetition_count = *value;
    } else {
      return std::unexpected{ParseError::kUnknownFlag};
    }
  }
  return options;
}

}  // namespace dse
