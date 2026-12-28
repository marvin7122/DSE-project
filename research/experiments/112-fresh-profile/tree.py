"""E112: print the operators of the plans of TPC-H queries with their actual rows and join conditions."""
import json, os, subprocess, sys

database = os.path.expanduser('~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb')
binary = os.path.expanduser('~/autoresearch/duckdb/bin/packed6')

def shell(*commands):
    arguments = [binary, database, '-readonly', '-noheader', '-list']
    for command in commands:
        arguments += ['-c', command]
    return subprocess.run(arguments, capture_output=True, text=True, check=True).stdout

def show(node, depth):
    info = node.get('extra_info') or {}
    keep = {k: info[k] for k in ('Join Type', 'Conditions', 'Table', 'Dynamic Filters', 'Filters', 'Groups') if k in info}
    print('  ' * depth + f"{node.get('name', '?').strip()} rows={node.get('intermediate_rows')} {json.dumps(keep)[:260]}")
    for child in node.get('children', []):
        show(child, depth + 1)

for number in sys.argv[1:]:
    query = shell(f'SELECT query FROM tpch_queries() WHERE query_nr = {number}').strip().rstrip(';')
    output = shell('SET unchained_join=true', 'SET unchained_aggregate=true', f'EXPLAIN (ANALYZE, FORMAT json) {query}')
    print(f'=== q{number}')
    for child in json.loads(output[output.index('{'):])['operator']:
        show(child, 0)
