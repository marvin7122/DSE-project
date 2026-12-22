#ifndef DSE_KEY_TRACE_H
#define DSE_KEY_TRACE_H

#include <cstdint>     // std::uint8_t
#include <expected>    // std::expected
#include <filesystem>  // std::filesystem::path
#include <span>        // std::span
#include <vector>      // std::vector

#include "join_tuple.h"  // dse::BuildTuple, dse::JoinKey

namespace dse {

// Represents why `load_key_column` rejected a key column file.
enum class KeyTraceLoadError : std::uint8_t {
  kCannotOpen,                // The file does not exist or cannot be opened or sized.
  kSizeNotMultipleOfKeySize,  // The file size is not a multiple of the 8 bytes of one key.
  kReadFailed,                // The file delivered fewer bytes than its size promised.
};

//______________________________________________________________________________________________________________________
// Return every key of the key column file at `key_column_path`, in file order, or the reason the file cannot be
// read as a key column. The checks run in the order of `KeyTraceLoadError`: a missing file reports
// `kCannotOpen` even though a missing file also has no readable content.
//
// The file format is one raw little-endian `uint64_t` per key and nothing else (no header, no count), so that
// a key column dumped by another program (see `tools/dump_tpch_keys.sql`) needs no conversion step that could
// reorder or rewrite the keys. An empty file is an empty key column. The key bits are preserved exactly: a
// stored key 1 loads as `JoinKey{1}`, because the point of a trace is that real key values (small sequential
// integers in TPC-H) reach the hash function unchanged, unlike the scrambled keys of `get_distinct_key`.
[[nodiscard]] std::expected<std::vector<JoinKey>, KeyTraceLoadError> load_key_column(
    const std::filesystem::path& key_column_path);

//______________________________________________________________________________________________________________________
// Return one build tuple per key of `build_keys`, in input order, with the row number (the position in
// `build_keys`, starting at 0) as payload, so that a replayed match identifies the build row it came from.
// The key bits are preserved exactly (see `load_key_column`); duplicate keys stay duplicate tuples, because
// a build column of a real join can repeat a key.
[[nodiscard]] std::vector<BuildTuple> build_tuples_from_keys(std::span<const JoinKey> build_keys);

}  // namespace dse

#endif  // DSE_KEY_TRACE_H
