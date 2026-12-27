#include "unchained_extension.hpp"

#include <utility>  // std::move

#include "column_ranges.h"                                      // dse::choose_range_source
#include "duckdb/main/config.hpp"                               // duckdb::DBConfig
#include "duckdb/optimizer/optimizer_extension.hpp"             // duckdb::OptimizerExtension
#include "duckdb/planner/operator/logical_comparison_join.hpp"  // duckdb::LogicalComparisonJoin
#include "logical_dense_aggregate.h"  // dse::LogicalDenseAggregate, dse::can_use_dense_aggregate
#include "logical_right_join.h"       // dse::LogicalRightJoin, dse::can_use_right_join
#include "logical_unchained_join.h"   // dse::LogicalUnchainedJoin, dse::can_use_unchained_join

namespace {

//______________________________________________________________________________________
// Replace every suitable aggregation in the plan below `plan`, including `plan` itself.
void replace_aggregates(duckdb::unique_ptr<duckdb::LogicalOperator>& plan) {
  for (duckdb::unique_ptr<duckdb::LogicalOperator>& child : plan->children) {
    replace_aggregates(child);
  }
  if (plan->type != duckdb::LogicalOperatorType::LOGICAL_AGGREGATE_AND_GROUP_BY) {
    return;
  }
  auto& aggregate = plan->Cast<duckdb::LogicalAggregate>();
  if (dse::can_use_dense_aggregate(aggregate)) {
    auto dense_aggregate = duckdb::make_uniq<dse::LogicalDenseAggregate>(aggregate);
    plan = std::move(dense_aggregate);
  }
}

//______________________________________________________________________________________
// Replace every suitable join in the plan below `plan`, including `plan` itself, of a query of `context`.
// `range_source` as in `LogicalUnchainedJoin`.
void replace_joins(duckdb::ClientContext& context, dse::RangeSource range_source,
                   duckdb::unique_ptr<duckdb::LogicalOperator>& plan) {
  for (duckdb::unique_ptr<duckdb::LogicalOperator>& child : plan->children) {
    replace_joins(context, range_source, child);
  }
  if (plan->type != duckdb::LogicalOperatorType::LOGICAL_COMPARISON_JOIN) {
    return;
  }
  auto& join = plan->Cast<duckdb::LogicalComparisonJoin>();
  if (dse::can_use_unchained_join(join)) {
    auto unchained_join = duckdb::make_uniq<dse::LogicalUnchainedJoin>(context, join, range_source);
    plan = std::move(unchained_join);
    return;
  }
  if (dse::can_use_right_join(join)) {
    auto right_join = duckdb::make_uniq<dse::LogicalRightJoin>(join);
    plan = std::move(right_join);
  }
}

//______________________________________________________________________________________
// Return whether the setting `name` is on.
bool is_enabled(duckdb::ClientContext& context, const duckdb::Identifier& name) {
  duckdb::Value value{};
  return context.TryGetCurrentSetting(name, value) && value.GetValue<bool>();
}

//______________________________________________________________________________________
// Replace the suitable joins and aggregations of `plan` whose setting is on. DuckDB calls this function after its own
// optimizer.
void optimize_plan(duckdb::OptimizerExtensionInput& input, duckdb::unique_ptr<duckdb::LogicalOperator>& plan) {
  const bool replaces_joins = is_enabled(input.context, "unchained_join");
  const bool replaces_aggregates = is_enabled(input.context, "unchained_aggregate");
  if (replaces_joins) {
    replace_joins(input.context, dse::choose_range_source(*plan), plan);
  }
  if (replaces_aggregates) {
    replace_aggregates(plan);
  }
  if (replaces_joins || replaces_aggregates) {
    plan->ResolveOperatorTypes();
  }
}

//______________________________________________________________________________________
// Register the setting and the optimizer step in the database of `loader`.
void load_extension(duckdb::ExtensionLoader& loader) {
  auto& config = duckdb::DBConfig::GetConfig(loader.GetDatabaseInstance());
  config.AddExtensionOption("unchained_join", "Compute suitable joins with the unchained hash table",
                            duckdb::LogicalType::BOOLEAN, duckdb::Value::BOOLEAN(true));
  // Off by default: the operator is not a join, so its effect is measured and reported apart (E081).
  config.AddExtensionOption("unchained_aggregate", "Compute suitable aggregations on dense keys in arrays",
                            duckdb::LogicalType::BOOLEAN, duckdb::Value::BOOLEAN(false));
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
