import sys, pathlib
root = pathlib.Path(sys.argv[1]) / 'duckdb_extension/src'
def sub(name, old, new):
    p = root / name; s = p.read_text()
    assert s.count(old) == 1, (name, old, s.count(old)); p.write_text(s.replace(old, new))
helper = ('#include <cstdlib>\n#include <string_view>\n'
          'inline bool has_fault(std::string_view name) {\n  const char* fault = std::getenv("E118_FAULT");\n'
          '  return fault != nullptr && name == fault;\n}\n')
p = 'physical_dense_aggregate.cpp'
sub(p, 'namespace dse {\n\nnamespace {', helper + 'namespace dse {\n\nnamespace {')
sub(p, '  if (results.has_value.has_value()) {\n    candidates.bits &=', '  if (!has_fault("null_passes") && results.has_value.has_value()) {\n    candidates.bits &=')
value = 'sums.get_sum(first_group + static_cast<std::size_t>(bit))'
sub(p, 'compare(' + value + ', bound)',
    'compare(has_fault("truncated_sum") ? duckdb::hugeint_t{static_cast<std::int64_t>(' + value + '.lower)} : ' + value + ', bound)')
if '#include <cstdint>' not in (root / p).read_text():
    sub(p, '#include <cstddef>      // std::size_t\n', '#include <cstddef>      // std::size_t\n#include <cstdint>\n')
sub(p, 'return select(std::greater<>{});', 'return has_fault("greater_is_or_equal") ? select(std::greater_equal<>{}) : select(std::greater<>{});')
# Two faults of the word-wise path: the last word of the bitmap keeps all groups, and the top bit of a word is lost.
sub(p, '    for (const GroupCondition& condition : conditions) {\n      part.remaining_bits =',
    '    for (const GroupCondition& condition : conditions) {\n      if (has_fault("last_word_unchecked") && part.word_index + 1 == state.word_count) {\n        break;\n      }\n      part.remaining_bits =')
sub(p, '  return selected;\n}', '  return has_fault("top_bit_lost") ? selected & (~std::uint64_t{0} >> 1U) : selected;\n}')
g = 'group_conditions.cpp'
sub(g, 'namespace dse {\n\nnamespace {', helper + '#include "duckdb/planner/expression/bound_cast_expression.hpp"\n'
    '#include "duckdb/planner/expression/bound_conjunction_expression.hpp"\nnamespace dse {\n\nnamespace {')
sub(g, '      return GroupComparison::kGreaterOrEqual;\n    default:\n',
    '      return GroupComparison::kGreaterOrEqual;\n    case duckdb::ExpressionType::COMPARE_DISTINCT_FROM:\n'
    '      if (has_fault("distinct_as_not_equal")) {\n        return GroupComparison::kNotEqual;\n      }\n'
    '      return std::nullopt;\n    default:\n')
sub(g, '  const duckdb::Expression& result = duckdb::BoundComparisonExpression::Left(function);\n',
    '  std::reference_wrapper<const duckdb::Expression> left = duckdb::BoundComparisonExpression::Left(function);\n'
    '  const bool ignores_cast = has_fault("cast_ignored") && duckdb::BoundCastExpression::IsCast(left.get());\n'
    '  if (ignores_cast) {\n    left = duckdb::BoundCastExpression::Child(left.get().Cast<duckdb::BoundFunctionExpression>());\n  }\n'
    '  const duckdb::Expression& result = left.get();\n')
sub(g, 'result.GetReturnType() != constant.GetReturnType()) {', '(!ignores_cast && result.GetReturnType() != constant.GetReturnType())) {')
sub(g, '  return binding.column_index.GetIndex();\n',
    '  const std::size_t index = binding.column_index.GetIndex();\n  return has_fault("wrong_function") && index > 0 ? index - 1 : index;\n')
sub(g, '  filter.SplitPredicates();\n',
    '  filter.SplitPredicates();\n  if (has_fault("or_as_and")) {\n    const std::size_t count = filter.expressions.size();\n'
    '    for (std::size_t i = 0; i < count; ++i) {\n      if (filter.expressions[i]->GetExpressionType() == duckdb::ExpressionType::CONJUNCTION_OR) {\n'
    '        auto& children = filter.expressions[i]->Cast<duckdb::BoundConjunctionExpression>().GetChildrenMutable();\n'
    '        auto first = std::move(children[0]);\n        for (std::size_t c = 1; c < children.size(); ++c) {\n'
    '          filter.expressions.push_back(std::move(children[c]));\n        }\n        filter.expressions[i] = std::move(first);\n'
    '      }\n    }\n  }\n')
sub(g, '  filter.expressions = std::move(remaining_expressions);\n',
    '  if (has_fault("rest_dropped") && !conditions.empty()) {\n    remaining_expressions.clear();\n  }\n'
    '  filter.expressions = std::move(remaining_expressions);\n')
u = 'unchained_extension.cpp'
sub(u, 'namespace {\n', helper + 'namespace {\n')
sub(u, 'if (!filter.projection_map.empty()) {', 'if (!has_fault("filter_always_removed") && !filter.projection_map.empty()) {')
sub(g, '  const duckdb::Expression& state = *function.GetChildren()[0];\n',
    '  if (has_fault("state_not_read")) {\n    return compared;\n  }\n  const duckdb::Expression& state = *function.GetChildren()[0];\n')
sub(g, '  return GroupCondition{.function_index = *function_index, .comparison = *comparison, .bound = *bound};\n',
    '  const bool is_state = state.has_value();\n'
    '  return GroupCondition{.function_index = *function_index,\n                        .comparison = *comparison,\n'
    '                        .bound = is_state && has_fault("state_bound_lowered") ? *bound - duckdb::hugeint_t{100} : *bound};\n')
sub(u, 'return expression->IsVolatile();', 'return !has_fault("volatile_projection_ignored") && expression->IsVolatile();')
sub(g, 'return (expression->IsVolatile() || expression->CanThrow()) &&',
    'return ((!has_fault("volatile_condition_ignored") && expression->IsVolatile()) ||\n                (!has_fault("throwing_condition_ignored") && expression->CanThrow())) &&')
