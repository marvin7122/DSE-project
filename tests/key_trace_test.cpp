#include "key_trace.h"

#include <gmock/gmock.h>  // EXPECT_THAT, matchers
#include <gtest/gtest.h>  // TEST

#include <array>         // std::array
#include <cstddef>       // std::size_t
#include <cstdint>       // std::uint64_t
#include <filesystem>    // std::filesystem::path, std::filesystem::remove, std::filesystem::temp_directory_path
#include <fstream>       // std::ofstream
#include <ios>           // std::ios::binary, std::ios::trunc, std::streamsize
#include <limits>        // std::numeric_limits
#include <ranges>        // std::views::iota
#include <span>          // std::span
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <system_error>  // std::error_code
#include <vector>        // std::vector

namespace {

using dse::BuildTuple;
using dse::JoinKey;
using dse::KeyTraceLoadError;
using ::testing::ElementsAreArray;

// Represents one temporary key column file in the system temporary directory; the file is removed when the
// object is destroyed, so that a failed test leaves no file behind for the next run to load by accident.
class TemporaryKeyColumnFile {
 private:
  std::filesystem::path file_path_{};  // The path of the temporary file; the file itself may not exist yet.

  //______________________________________________________________________________________
  // Return the path of the temporary file.
  [[nodiscard]] const std::filesystem::path& read_file_path() const { return file_path_; }

  //______________________________________________________________________________________
  // Remove the temporary file if it exists; a file that is already gone is not an error.
  void remove_file() {
    std::error_code removal_error{};
    std::filesystem::remove(file_path_, removal_error);
  }

 public:
  //______________________________________________________________________________________
  // Construct the file handle for the name `dse_key_trace_test_<file_name_suffix>.u64` in the temporary
  // directory, and remove a file of that name that a previous aborted run left behind.
  explicit TemporaryKeyColumnFile(std::string_view file_name_suffix)
      : file_path_{std::filesystem::temp_directory_path() /
                   ("dse_key_trace_test_" + std::string{file_name_suffix} + ".u64")} {
    remove_file();
  }

  //______________________________________________________________________________________
  // Remove the temporary file.
  ~TemporaryKeyColumnFile() { remove_file(); }  // DESTRUCTOR

  TemporaryKeyColumnFile(const TemporaryKeyColumnFile&) = delete;             // COPY-CONSTRUCTOR
  TemporaryKeyColumnFile& operator=(const TemporaryKeyColumnFile&) = delete;  // COPY-ASSIGNMENT
  TemporaryKeyColumnFile(TemporaryKeyColumnFile&&) = delete;                  // MOVE-CONSTRUCTOR
  TemporaryKeyColumnFile& operator=(TemporaryKeyColumnFile&&) = delete;       // MOVE-ASSIGNMENT

  //______________________________________________________________________________________
  // Return the path of the temporary file.
  [[nodiscard]] const std::filesystem::path& get_file_path() const { return read_file_path(); }
};

//______________________________________________________________________________________________________________________
// Write `raw_bytes` to the file at `file_path`, replacing its previous content, so that a test controls
// every byte that `load_key_column` reads.
void write_raw_bytes(const std::filesystem::path& file_path, std::span<const char> raw_bytes) {
  std::ofstream raw_output{file_path, std::ios::binary | std::ios::trunc};
  ASSERT_TRUE(raw_output.is_open());
  raw_output.write(raw_bytes.data(), static_cast<std::streamsize>(raw_bytes.size()));
  ASSERT_TRUE(raw_output.good());
}

//______________________________________________________________________________________________________________________
// Write every key of `key_bits` to the file at `file_path` as 8 little-endian bytes (least significant
// byte first), the format of `load_key_column`, byte by byte so that the test does not depend on the
// host byte order that the loader assumes.
void write_key_column(const std::filesystem::path& file_path, std::span<const std::uint64_t> key_bits) {
  std::ofstream key_column_output{file_path, std::ios::binary | std::ios::trunc};
  ASSERT_TRUE(key_column_output.is_open());
  for (const std::uint64_t bits : key_bits) {
    for (const unsigned byte_shift : std::views::iota(0U, 64U) | std::views::stride(8U)) {
      key_column_output.put(static_cast<char>((bits >> byte_shift) & 0xFFU));
    }
  }
  ASSERT_TRUE(key_column_output.good());
}

//______________________________________________________________________________________________________________________
// Return the key values of `keys`, in order, so that a test compares key columns as plain numbers.
std::vector<std::uint64_t> get_key_bits(std::span<const JoinKey> keys) {
  std::vector<std::uint64_t> key_bits{};
  key_bits.reserve(keys.size());
  for (const JoinKey key : keys) {
    key_bits.push_back(key.bits);
  }
  return key_bits;
}

//______________________________________________________________________________________________________________________
// Return the key values of `build_tuples`, in order.
std::vector<std::uint64_t> get_tuple_key_bits(std::span<const BuildTuple> build_tuples) {
  std::vector<std::uint64_t> key_bits{};
  key_bits.reserve(build_tuples.size());
  for (const BuildTuple& build_tuple : build_tuples) {
    key_bits.push_back(build_tuple.key.bits);
  }
  return key_bits;
}

//______________________________________________________________________________________________________________________
// Return the payload values of `build_tuples`, in order.
std::vector<std::uint64_t> get_tuple_payload_bits(std::span<const BuildTuple> build_tuples) {
  std::vector<std::uint64_t> payload_bits{};
  payload_bits.reserve(build_tuples.size());
  for (const BuildTuple& build_tuple : build_tuples) {
    payload_bits.push_back(build_tuple.payload.bits);
  }
  return payload_bits;
}

//______________________________________________________________________________________________________________________
// Intent: a written key column loads back with every key bit preserved and in file order, including the
// extreme keys 0 and the largest `uint64_t`, a repeated key, and a key that uses every byte.
TEST(KeyTrace, roundTripPreservesKeyBitsAndOrder) {
  const TemporaryKeyColumnFile key_file{"round_trip"};
  const std::vector<std::uint64_t> written_key_bits{
      0, std::numeric_limits<std::uint64_t>::max(), 1, 0x0102'0304'0506'0708ULL, 600'000, 0};
  write_key_column(key_file.get_file_path(), written_key_bits);

  const auto loaded_keys = dse::load_key_column(key_file.get_file_path());
  ASSERT_TRUE(loaded_keys.has_value());
  EXPECT_THAT(get_key_bits(*loaded_keys), ElementsAreArray(written_key_bits));
}

//______________________________________________________________________________________________________________________
// Intent: an empty file is an empty key column, not an error.
TEST(KeyTrace, emptyFileLoadsAsEmptyColumn) {
  const TemporaryKeyColumnFile key_file{"empty"};
  write_key_column(key_file.get_file_path(), {});

  const auto loaded_keys = dse::load_key_column(key_file.get_file_path());
  ASSERT_TRUE(loaded_keys.has_value());
  EXPECT_TRUE(loaded_keys->empty());
}

//______________________________________________________________________________________________________________________
// Intent: a file that does not exist reports `kCannotOpen`, not an empty column.
TEST(KeyTrace, missingFileReportsCannotOpen) {
  const TemporaryKeyColumnFile key_file{"missing"};  // The constructor removed the file; nothing creates it.

  const auto loaded_keys = dse::load_key_column(key_file.get_file_path());
  ASSERT_FALSE(loaded_keys.has_value());
  EXPECT_EQ(loaded_keys.error(), KeyTraceLoadError::kCannotOpen);
}

//______________________________________________________________________________________________________________________
// Intent: a file whose size is not a multiple of 8 bytes (here 7) reports `kSizeNotMultipleOfKeySize`
// instead of loading a truncated last key.
TEST(KeyTrace, oddFileSizeReportsSizeNotMultipleOfKeySize) {
  const TemporaryKeyColumnFile key_file{"odd_size"};
  const std::array<char, 7> seven_bytes{1, 2, 3, 4, 5, 6, 7};
  write_raw_bytes(key_file.get_file_path(), seven_bytes);

  const auto loaded_keys = dse::load_key_column(key_file.get_file_path());
  ASSERT_FALSE(loaded_keys.has_value());
  EXPECT_EQ(loaded_keys.error(), KeyTraceLoadError::kSizeNotMultipleOfKeySize);
}

//______________________________________________________________________________________________________________________
// Intent: the sequential keys 0 to 15 (the shape of TPC-H keys) become build tuples with unchanged keys
// and the row number as payload, in input order; no scrambling through `get_distinct_key` happens.
TEST(KeyTrace, buildTuplesKeepSequentialKeysAndRowNumberPayloads) {
  constexpr std::size_t kKeyCount = 16;
  std::vector<JoinKey> sequential_keys{};
  std::vector<std::uint64_t> expected_values{};
  for (const std::size_t key_value : std::views::iota(std::size_t{0}, kKeyCount)) {
    sequential_keys.push_back(JoinKey{key_value});
    expected_values.push_back(key_value);
  }

  const std::vector<BuildTuple> build_tuples = dse::build_tuples_from_keys(sequential_keys);
  ASSERT_EQ(build_tuples.size(), kKeyCount);
  EXPECT_THAT(get_tuple_key_bits(build_tuples), ElementsAreArray(expected_values));
  EXPECT_THAT(get_tuple_payload_bits(build_tuples), ElementsAreArray(expected_values));
}

//______________________________________________________________________________________________________________________
// Intent: duplicate and extreme build keys stay as they are, every key becomes exactly one tuple, and an
// empty key column becomes an empty build side.
TEST(KeyTrace, buildTuplesKeepDuplicateAndExtremeKeys) {
  const std::vector<JoinKey> build_keys{JoinKey{7}, JoinKey{7}, JoinKey{0},
                                        JoinKey{std::numeric_limits<std::uint64_t>::max()}};
  const std::vector<std::uint64_t> expected_key_bits{7, 7, 0, std::numeric_limits<std::uint64_t>::max()};
  const std::vector<std::uint64_t> expected_payload_bits{0, 1, 2, 3};

  const std::vector<BuildTuple> build_tuples = dse::build_tuples_from_keys(build_keys);
  ASSERT_EQ(build_tuples.size(), build_keys.size());
  EXPECT_THAT(get_tuple_key_bits(build_tuples), ElementsAreArray(expected_key_bits));
  EXPECT_THAT(get_tuple_payload_bits(build_tuples), ElementsAreArray(expected_payload_bits));
  EXPECT_TRUE(dse::build_tuples_from_keys({}).empty());
}

}  // namespace
