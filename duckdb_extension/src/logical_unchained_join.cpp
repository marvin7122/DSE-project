#include "logical_unchained_join.h"

#include <cassert>  // assert
#include <utility>  // std::move

#include "duckdb/execution/column_binding_resolver.hpp"              // duckdb::ColumnBindingResolver
#include "duckdb/execution/physical_plan_generator.hpp"              // duckdb::PhysicalPlanGenerator
#include "duckdb/planner/expression/bound_reference_expression.hpp"  // duckdb::BoundReferenceExpression
#include "key_types.h"                                               // dse::is_supported_key_type
#include "physical_unchained_join.h"                                 // dse::PhysicalUnchainedJoin

namespace dse {

//______________________________________________________________________________________________________________________
bool can_use_unchained_join(const duckdb::LogicalComparisonJoin& join) {
  // Nothing is assumed about the argument: every join of a DuckDB plan is legal.
  if (join.join_type != duckdb::JoinType::INNER || join.conditions.size() != 1 ||
      !join.duplicate_eliminated_columns.empty()) {
    return false;
  }
  const duckdb::JoinCondition& condition = join.conditions[0];
  if (!condition.IsComparison() || condition.GetComparisonType() != duckdb::ExpressionType::COMPARE_EQUAL) {
    return false;
  }
  const duckdb::Expression& probe_key = condition.GetLHS();
  const duckdb::Expression& build_key = condition.GetRHS();
  return probe_key.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF &&
         build_key.GetExpressionType() == duckdb::ExpressionType::BOUND_COLUMN_REF &&
         probe_key.GetReturnType() == build_key.GetReturnType() &&
         is_supported_key_type(build_key.GetReturnType().InternalType());
}

//______________________________________________________________________________________________________________________
LogicalUnchainedJoin::LogicalUnchainedJoin(duckdb::LogicalComparisonJoin& join)
    : probe_projection_{join.left_projection_map},
      build_projection_{join.right_projection_map},
      scan_filters_{std::move(join.filter_pushdown)} {
  assert(can_use_unchained_join(join) && "LogicalUnchainedJoin got a join that it cannot compute.");
  children = std::move(join.children);
  expressions.push_back(std::move(join.conditions[0].LeftReference()));
  expressions.push_back(std::move(join.conditions[0].RightReference()));
  if (join.has_estimated_cardinality) {
    SetEstimatedCardinality(join.estimated_cardinality);
  }
}

//______________________________________________________________________________________________________________________
void LogicalUnchainedJoin::ResolveTypes() {
  types = MapTypes(children[0]->types, probe_projection_);
  const auto build_types = MapTypes(children[1]->types, build_projection_);
  types.insert(types.end(), build_types.begin(), build_types.end());
}

//______________________________________________________________________________________________________________________
duckdb::vector<duckdb::ColumnBinding> LogicalUnchainedJoin::GetColumnBindings() {
  auto bindings = MapBindings(children[0]->GetColumnBindings(), probe_projection_);
  const auto build_bindings = MapBindings(children[1]->GetColumnBindings(), build_projection_);
  bindings.insert(bindings.end(), build_bindings.begin(), build_bindings.end());
  return bindings;
}

//______________________________________________________________________________________________________________________
void LogicalUnchainedJoin::ResolveColumnBindings(duckdb::ColumnBindingResolver& resolver,
                                                 duckdb::vector<duckdb::ColumnBinding>& bindings) {
  // Each key is resolved against the columns of its own side, so it is visited directly after this side.
  resolver.VisitOperator(*children[0]);
  resolver.VisitExpression(&expressions.front());
  resolver.VisitOperator(*children[1]);
  resolver.VisitExpression(&expressions.back());
  bindings = GetColumnBindings();
}

//______________________________________________________________________________________________________________________
duckdb::PhysicalOperator& LogicalUnchainedJoin::CreatePlan(duckdb::ClientContext& /*context*/,
                                                           duckdb::PhysicalPlanGenerator& planner) {
  duckdb::PhysicalOperator& probe_side = planner.CreatePlan(*children[0]);
  duckdb::PhysicalOperator& build_side = planner.CreatePlan(*children[1]);
  const JoinColumns join_columns{
      .probe_key_column = expressions[0]->Cast<duckdb::BoundReferenceExpression>().Index(),
      .build_key_column = expressions[1]->Cast<duckdb::BoundReferenceExpression>().Index(),
      .probe_output_columns = duckdb::PhysicalJoin::FillProjectionMap(probe_side, probe_projection_),
      .build_output_columns = duckdb::PhysicalJoin::FillProjectionMap(build_side, build_projection_)};
  duckdb::vector<duckdb::JoinCondition> conditions{};
  conditions.emplace_back(expressions[0]->Copy(), expressions[1]->Copy(), duckdb::ExpressionType::COMPARE_EQUAL);
  return planner.Make<PhysicalUnchainedJoin>(*this, JoinSides{.probe_side = probe_side, .build_side = build_side},
                                             join_columns, std::move(conditions), std::move(scan_filters_));
}

}  // namespace dse
