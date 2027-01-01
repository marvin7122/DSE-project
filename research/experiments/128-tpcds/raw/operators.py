# E128: per query the share of the operator time (EXPLAIN ANALYZE, 1 thread) that joins take, and of the cycles that
# our functions and DuckDB's join functions take. Usage: operators.py <prof folder> <csv to write>
import collections, json, pathlib, re, sys

folder = pathlib.Path(sys.argv[1])
JOINS = {'HASH_JOIN', 'UNCHAINED_JOIN', 'NESTED_LOOP_JOIN', 'CROSS_PRODUCT', 'PIECEWISE_MERGE_JOIN'}
DUCKDB_JOIN = re.compile(r'JoinHashTable|PhysicalHashJoin|PerfectHashJoin|PhysicalComparisonJoin|TemplatedMatch|RowMatcher|'
                         r'PhysicalNestedLoopJoin|PhysicalCrossProduct')


def walk(node):
    yield node
    for child in node.get('children', node.get('operator', [])):
        yield from walk(child)


def operator_times(path):
    text = path.read_text()
    plan = json.loads(text[text.index('{'):])
    times = collections.Counter()
    for node in walk(plan):
        name = node.get('name')
        if name is not None:
            times[name.strip()] += float(node.get('timing', 0))
    return times


def cycles(path):
    functions, current = collections.Counter(), ''
    for line in path.read_text(errors='replace').splitlines():
        if line.startswith('# Samples'):
            current = line
        elif "'cycles" in current:
            period, symbol = line.split(None, 1)
            functions[symbol.strip()] += int(period)
    return functions


with open(sys.argv[2], 'w') as out:
    out.write('query,side,operator_ms,join_share,cycles_ours_16,cycles_join_16,cycles_ours_1,cycles_join_1,total_cycles_1,'
              'total_cycles_16\n')
    for number in range(1, 100):
        for side in ('ours', 'duckdb'):
            times = operator_times(folder / 'analyze' / f'tpcds{number}-{side}.txt')
            total = sum(times.values())
            join = sum(v for k, v in times.items() if k.upper().replace(' ', '_') in JOINS)
            row = [f'tpcds{number}', side, f'{1000 * total:.0f}', f'{join / total if total else 0:.3f}']
            totals = []
            for threads in (16, 1):
                functions = cycles(folder / 'report' / f'tpcds{number}-{side}-{threads}.txt')
                all_cycles = sum(functions.values())
                totals.append(all_cycles)
                for match in (lambda k: 'dse::' in k, lambda k: DUCKDB_JOIN.search(k) is not None):
                    row.append(f'{sum(v for k, v in functions.items() if match(k)) / all_cycles:.3f}')
            out.write(','.join(row + [str(totals[1]), str(totals[0])]) + '\n')
