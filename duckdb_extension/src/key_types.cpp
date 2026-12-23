#include "key_types.h"

namespace dse {

//______________________________________________________________________________________________________________________
bool is_supported_key_type(duckdb::PhysicalType type) {
  switch (type) {
    case duckdb::PhysicalType::INT8:
    case duckdb::PhysicalType::INT16:
    case duckdb::PhysicalType::INT32:
    case duckdb::PhysicalType::INT64:
    case duckdb::PhysicalType::UINT8:
    case duckdb::PhysicalType::UINT16:
    case duckdb::PhysicalType::UINT32:
    case duckdb::PhysicalType::UINT64:
      return true;
    default:
      return false;
  }
}

}  // namespace dse
