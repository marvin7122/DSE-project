#ifndef DSE_KEY_TYPES_H
#define DSE_KEY_TYPES_H

#include <cstdint>  // std::int8_t and the other integer types

#include "duckdb.hpp"
#include "join_tuple.h"  // dse::SizedBuildTuple

namespace dse {

// The tuple of the table: the key and, as the payload, the address of the row with the output columns or a value.
using RowTuple = SizedBuildTuple<16>;

//______________________________________________________________________________________________________________________
// Return whether a key column of physical type `type` can be converted to a `JoinKey` without loss.
[[nodiscard]] bool is_supported_key_type(duckdb::PhysicalType type);

//______________________________________________________________________________________________________________________
// Call `function.template operator()<T>()` for the C++ type `T` of the physical type `type`.
// Requires: `is_supported_key_type(type)`.
template <typename Function>
void call_with_key_type(duckdb::PhysicalType type, Function function) {
  switch (type) {
    case duckdb::PhysicalType::INT8:
      return function.template operator()<std::int8_t>();
    case duckdb::PhysicalType::INT16:
      return function.template operator()<std::int16_t>();
    case duckdb::PhysicalType::INT32:
      return function.template operator()<std::int32_t>();
    case duckdb::PhysicalType::INT64:
      return function.template operator()<std::int64_t>();
    case duckdb::PhysicalType::UINT8:
      return function.template operator()<std::uint8_t>();
    case duckdb::PhysicalType::UINT16:
      return function.template operator()<std::uint16_t>();
    case duckdb::PhysicalType::UINT32:
      return function.template operator()<std::uint32_t>();
    case duckdb::PhysicalType::UINT64:
      return function.template operator()<std::uint64_t>();
    default:
      throw duckdb::InternalException("The unchained join got a key column of an unsupported type");
  }
}

}  // namespace dse

#endif  // DSE_KEY_TYPES_H
