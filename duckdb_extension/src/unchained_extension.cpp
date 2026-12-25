#include "unchained_extension.hpp"

#include <utility>  // std::move

#include "duckdb/main/config.hpp"                               // duckdb::DBConfig
#include "duckdb/optimizer/optimizer_extension.hpp"             // duckdb::OptimizerExtension
#include "duckdb/planner/operator/logical_comparison_join.hpp"  // duckdb::LogicalComparisonJoin
#include "logical_right_join.h"                                 // dse::LogicalRightJoin, dse::can_use_right_join
#include "logical_unchained_join.h"  // dse::LogicalUnchainedJoin, dse::can_use_unchained_join

namespace {

//______________________________________________________________________________________
// Replace every suitable join in the plan below `plan`, including `plan` itself.
void replace_joins(duckdb::unique_ptr<duckdb::LogicalOperator>& plan) {
  for (duckdb::unique_ptr<duckdb::LogicalOperator>& child : plan->children) {
    replace_joins(child);
  }
  if (plan->type != duckdb::LogicalOperatorType::LOGICAL_COMPARISON_JOIN) {
    return;
  }
  auto& join = plan->Cast<duckdb::LogicalComparisonJoin>();
  if (dse::can_use_unchained_join(join)) {
    auto unchained_join = duckdb::make_uniq<dse::LogicalUnchainedJoin>(join);
    plan = std::move(unchained_join);
    return;
  }
  if (dse::can_use_right_join(join)) {
    auto right_join = duckdb::make_uniq<dse::LogicalRightJoin>(join);
    plan = std::move(right_join);
  }
}

//______________________________________________________________________________________
// Replace the suitable joins of `plan` if the setting `unchained_join` is on. DuckDB calls this function after its own
// optimizer.
void optimize_plan(duckdb::OptimizerExtensionInput& input, duckdb::unique_ptr<duckdb::LogicalOperator>& plan) {
  duckdb::Value is_enabled{};
  if (input.context.TryGetCurrentSetting("unchained_join", is_enabled) && is_enabled.GetValue<bool>()) {
    replace_joins(plan);
    plan->ResolveOperatorTypes();
  }
}

//______________________________________________________________________________________
// Register the setting and the optimizer step in the database of `loader`.
void load_extension(duckdb::ExtensionLoader& loader) {
  auto& config = duckdb::DBConfig::GetConfig(loader.GetDatabaseInstance());
  config.AddExtensionOption("unchained_join", "Compute suitable joins with the unchained hash table",
                            duckdb::LogicalType::BOOLEAN, duckdb::Value::BOOLEAN(true));
  duckdb::OptimizerExtension optimizer_extension{};
  optimizer_extension.optimize_function = optimize_plan;
  duckdb::OptimizerExtension::Register(config, std::move(optimizer_extension));
}

}  // namespace

namespace duckdb {

//______________________________________________________________________________________________________________________
void UnchainedExtension::Load(ExtensionLoader& loader) { load_extension(loader); }

//______________________________________________________________________________________________________________________
std::string UnchainedExtension::Name() { return "unchained"; }

//______________________________________________________________________________________________________________________
std::string UnchainedExtension::Version() const { return "0.1"; }

}  // namespace duckdb

extern "C" {

DUCKDB_CPP_EXTENSION_ENTRY(unchained, loader) { load_extension(loader); }
}
