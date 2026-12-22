#include "key_trace.h"

#include <bit>           // std::endian
#include <cassert>       // assert
#include <cstddef>       // std::size_t
#include <fstream>       // std::ifstream
#include <ios>           // std::ios::binary, std::streamsize
#include <ranges>        // std::views::iota
#include <system_error>  // std::error_code
#include <type_traits>   // std::is_trivially_copyable_v

namespace dse {

// The loader reads the file bytes straight into the key storage, so the host must store a `uint64_t` in the
// little-endian order of the file format, and a `JoinKey` must be exactly those 8 bytes. Both hold on every
// platform this project builds for (x86-64, for the `crc32` instruction of `key_hash.h`); the assertions make
// a port to a big-endian host fail at compile time instead of byte-swapping every key silently.
static_assert(std::endian::native == std::endian::little,
              "load_key_column() reads little-endian key files into native storage and needs a little-endian host.");
static_assert(sizeof(JoinKey) == 8 && std::is_trivially_copyable_v<JoinKey>,
              "A JoinKey must be exactly the 8 trivially copyable bytes that a key column file stores per key.");

//______________________________________________________________________________________________________________________
std::expected<std::vector<JoinKey>, KeyTraceLoadError> load_key_column(const std::filesystem::path& key_column_path) {
  // Nothing is assumed about the argument: every path is legal, and an unusable path reports `kCannotOpen`.
  std::error_code size_error{};
  const std::uintmax_t file_byte_count = std::filesystem::file_size(key_column_path, size_error);
  if (size_error) {
    return std::unexpected{KeyTraceLoadError::kCannotOpen};
  }
  if (file_byte_count % sizeof(JoinKey) != 0) {
    return std::unexpected{KeyTraceLoadError::kSizeNotMultipleOfKeySize};
  }

  std::ifstream key_column_input{key_column_path, std::ios::binary};
  if (!key_column_input.is_open()) {
    return std::unexpected{KeyTraceLoadError::kCannotOpen};
  }

  // `keys[i]` = the key stored at bytes `[8 * i, 8 * i + 8)` of the file; the default key 0 is a placeholder
  // that the read below overwrites for every index.
  const auto key_count = static_cast<std::size_t>(file_byte_count / sizeof(JoinKey));
  std::vector<JoinKey> keys(key_count);
  if (key_count == 0) {
    return keys;
  }
  // `std::ifstream::read` is the interface that forces a raw `char*`: it fills untyped storage. The span of
  // keys stays owned by `keys`; only the byte count crosses into the stream.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): see above.
  char* const key_bytes = reinterpret_cast<char*>(keys.data());
  key_column_input.read(key_bytes, static_cast<std::streamsize>(file_byte_count));
  if (!key_column_input || key_column_input.gcount() != static_cast<std::streamsize>(file_byte_count)) {
    return std::unexpected{KeyTraceLoadError::kReadFailed};
  }
  assert(keys.size() == key_count && "load_key_column() must return one key per 8 file bytes.");
  return keys;
}

//______________________________________________________________________________________________________________________
std::vector<BuildTuple> build_tuples_from_keys(std::span<const JoinKey> build_keys) {
  // Nothing is assumed about the argument: every key sequence, the empty one included, is a legal build side.
  std::vector<BuildTuple> build_tuples{};
  build_tuples.reserve(build_keys.size());
  for (const std::size_t row_number : std::views::iota(std::size_t{0}, build_keys.size())) {
    build_tuples.push_back(BuildTuple{.key = build_keys[row_number], .payload = Payload{row_number}});
  }
  assert(build_tuples.size() == build_keys.size() && "build_tuples_from_keys() must return one tuple per build key.");
  return build_tuples;
}

}  // namespace dse
