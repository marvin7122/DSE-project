#ifndef DSE_JOIN_TABLE_H
#define DSE_JOIN_TABLE_H

#include <cstddef>   // std::size_t
#include <optional>  // std::optional
#include <variant>   // std::monostate, std::variant
#include <vector>    // std::vector

#include "bucket_table.h"          // dse::BasicBucketTable, dse::DuplicateKeys
#include "dense_key_table.h"       // dse::BasicDenseKeyTable, dse::KeyRange
#include "unchained_hash_table.h"  // dse::BasicUnchainedHashTable
#include "worker_team.h"           // dse::WorkerTeam

namespace dse {

// The table of a join: none before `Finalize`, a table without hashing for keys from a small range, a table with one
// memory access per probe for other unique keys, or else the unchained table. Evidence: research/experiments/067-* and
// 072-*.
template <typename Tuple>
using JoinTable =
    std::variant<std::monostate, BasicDenseKeyTable<Tuple>, BasicBucketTable<Tuple>, BasicUnchainedHashTable<Tuple>>;

//______________________________________________________________________________________________________________________
// Let `table` hold the tuples of all `tuple_blocks`, which hold `tuple_count` tuples together with keys in `key_range`,
// built by `team`. There is no `key_range` if there is no tuple. With `DuplicateKeys::kKeepOne`, the bucket table drops
// tuples whose key it already has; the other two tables keep all tuples.
template <typename Tuple>
void build_table(const std::vector<std::vector<Tuple>>& tuple_blocks, std::size_t tuple_count,
                 const std::optional<KeyRange>& key_range, DuplicateKeys duplicate_keys, WorkerTeam& team,
                 JoinTable<Tuple>& table);

}  // namespace dse

#endif  // DSE_JOIN_TABLE_H
