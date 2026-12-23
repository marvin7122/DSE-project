#ifndef DSE_UNCHAINED_EXTENSION_HPP
#define DSE_UNCHAINED_EXTENSION_HPP

#include "duckdb.hpp"

namespace duckdb {

//______________________________________________________________________________________________________________________
// Represents the DuckDB extension `unchained`. It adds the setting `unchained_join` (on by default) and replaces
// suitable hash joins by `dse::PhysicalUnchainedJoin`. The namespace, the class name and the file name are dictated by
// DuckDB.
class UnchainedExtension : public Extension {
 public:
  void Load(ExtensionLoader& loader) override;
  std::string Name() override;
  std::string Version() const override;
};

}  // namespace duckdb

#endif  // DSE_UNCHAINED_EXTENSION_HPP
