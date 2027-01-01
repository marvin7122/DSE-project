# E128: joins per query in total and in our operators, and what blocks every other join, from the plans of correct.sh
# (EXPLAIN (FORMAT json) with ours on and off). Usage: coverage.py <folder of the plans> <per-query csv to write>
import collections, json, pathlib, re, sys

folder = pathlib.Path(sys.argv[1])
# Key columns of the joins that stay with DuckDB that hold text; `#n` columns are listed per query.
TEXT = set('customer_id item_id i_category i_brand s_store_name s_company_name cc_name ca_county ca_state ctr_state '
           'i_manufact ca_zip s_zip store_name store_zip s_store_id1 s_store_id2 i_item_id i_color s_county '
           's_state cd_marital_status cd_education_status'.split())
TEXT_BY_POSITION = {8, 38, 41, 56, 60, 87}  # INTERSECT and EXCEPT of zips or names, and IN lists of item ids
SUPPORTED = {'INNER', 'SEMI', 'RIGHT_SEMI', 'RIGHT_ANTI'}


def walk(node):
    yield node
    for child in node.get('children', []):
        yield from walk(child)


def joins(path):
    for root in json.loads(path.read_text()):
        for node in walk(root):
            if node['name'] in ('HASH_JOIN', 'NESTED_LOOP_JOIN', 'UNCHAINED_JOIN', 'CROSS_PRODUCT',
                                'PIECEWISE_MERGE_JOIN', 'BLOCKWISE_NL_JOIN', 'IE_JOIN', 'ASOF_JOIN',
                                'LEFT_DELIM_JOIN', 'RIGHT_DELIM_JOIN'):
                yield node


def blockers(query, node):
    info = node['extra_info']
    kind = info['Join Type']
    if node['name'] != 'HASH_JOIN':
        return ['no equality condition (nested loop)']
    conditions = info['Conditions'] if isinstance(info['Conditions'], list) else [info['Conditions']]
    found, keys = set(), []
    if kind not in SUPPORTED:
        found.add(f'join type {kind}')
    for condition in conditions:
        simple = re.fullmatch(r'([#\w]+) (=|!=|<|>|<=|>=|IS NOT DISTINCT FROM) ([#\w]+)', condition)
        if simple:
            left, comparison, right = simple.groups()
            if comparison in ('=', 'IS NOT DISTINCT FROM'):
                text = left in TEXT or right in TEXT or (left.startswith('#') and query in TEXT_BY_POSITION)
                keys.append(text)
                if text:
                    found.add('text key')
                if comparison == 'IS NOT DISTINCT FROM' and kind in ('INNER', 'SEMI'):
                    found.add('NULL equals NULL')
            elif not (kind.startswith('RIGHT_') and comparison == '!='):
                found.add('condition <>, < or >=')
        elif condition.startswith('((') or condition.startswith('(CASE') or 'SUBQUERY' in condition or \
                re.search(r' [<>]=? ', condition):
            found.add('condition on expressions')
        else:
            found.add('computed key')
    if kind.startswith('RIGHT_') and len(keys) > 1:
        found.add('several keys (RIGHT_SEMI, RIGHT_ANTI)')
    assert found, (query, kind, conditions)
    return sorted(found)


rows, by_blockers, by_type, totals = [], collections.Counter(), collections.Counter(), collections.Counter()
alone = collections.Counter()
for query in range(1, 100):
    ours = list(joins(folder / f'tpcds{query}-ours.json'))
    duckdb = list(joins(folder / f'tpcds{query}-duckdb.json'))
    assert len(ours) == len(duckdb), query
    cross = sum(n['name'] == 'CROSS_PRODUCT' for n in ours)
    replaced = sum(n['name'] == 'UNCHAINED_JOIN' for n in ours)
    others = [n for n in ours if n['name'] not in ('UNCHAINED_JOIN', 'CROSS_PRODUCT')]
    reasons = []
    for node in others:
        found = blockers(query, node)
        by_blockers[' + '.join(found)] += 1
        by_type[node['extra_info']['Join Type'], node['name']] += 1
        if len(found) == 1:
            alone[found[0]] += 1
        reasons.append(' + '.join(found))
    dense = sum(n['name'] == 'DENSE_AGGREGATE' for root in json.loads((folder / f'tpcds{query}-ours.json').read_text())
                for n in walk(root))
    total = replaced + len(others)
    totals.update(joins=total, ours=replaced, cross=cross, dense=dense)
    totals['queries with a join of ours'] += replaced > 0
    totals['queries with all joins ours'] += total > 0 and replaced == total
    rows.append((f'tpcds{query}', total, replaced, cross, dense, '; '.join(reasons)))
with open(sys.argv[2], 'w') as out:
    out.write('query,joins,ours,cross_products,dense_aggregates,reasons_of_the_others\n')
    for row in rows:
        out.write(','.join(f'"{x}"' if ';' in str(x) or ',' in str(x) else str(x) for x in row) + '\n')
print(dict(totals))
print('without a join of ours and without dense aggregation:', ' '.join(r[0] for r in rows if r[2] + r[4] == 0))
print('other joins by type:', dict(by_type))
for name, count in by_blockers.most_common():
    print(count, name)
print('sole blocker:', dict(alone))
