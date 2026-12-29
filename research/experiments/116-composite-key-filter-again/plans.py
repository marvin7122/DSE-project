"""E116 part A: plans and pushed filters of the seven binaries, compared literally, and the time per operator."""
import collections, json, statistics, sys
from common import *

BINARIES = ['packed6', 'e114-base2', 'e114-base3', 'e114-f1', 'e114-f2', 'e114-f3', 'packed6-control']
THREADS = sys.argv[2]
query = query_text(sys.argv[1])
NOT_PLAN = {'timing', 'io', 'latency', 'total_bytes_read', 'total_read_time', 'total_read_operations'}


def explain(binary):
    text = shell(binary, '.mode list\n.headers off\n'
                 f'SET threads = {THREADS};\nSET unchained_join = true;\nSET unchained_aggregate = true;\n'
                 f'EXPLAIN (ANALYZE, FORMAT json) {query};\n')
    return json.loads(text[text.index('{'):])


def without_times(node):
    if isinstance(node, dict):
        return {key: without_times(value) for key, value in node.items() if key not in NOT_PLAN}
    if isinstance(node, list):
        return [without_times(value) for value in node]
    return node


def operators(node, path=''):
    for index, child in enumerate(node):
        name = f"{path}{index}.{child['name'].strip()}"
        yield name, child['timing']
        yield from operators(child.get('children', []), name + '/')


times = {b: collections.defaultdict(list) for b in BINARIES}
plans = {}
for round_index in range(40):
    with idle_machine():
        for binary in BINARIES[round_index % 7:] + BINARIES[:round_index % 7]:
            result = explain(binary)
            plans.setdefault(binary, collections.Counter())[
                json.dumps(without_times(result['operator']), sort_keys=True)] += 1
            for name, seconds in operators(result['operator']):
                times[binary][name].append(seconds)
reference = plans['packed6'].most_common(1)[0][0]
for binary in BINARIES:
    print(binary, 'distinct plans without times:', len(plans[binary]),
          '| equal to packed6:', set(plans[binary]) == set(plans['packed6']))
with open(f'{ROOT}/e116/plan-{sys.argv[1]}-{THREADS}.json', 'w') as out:
    json.dump(json.loads(reference), out, indent=1)
print(f'\ntime per operator, summed over threads, ms, median of 40 starts, one execution each, {THREADS} threads')
print(f"{'operator':70}" + ''.join(f'{b:>16}' for b in BINARIES))
for name in times['packed6']:
    print(f"{name.split('/')[-1] + ' d' + str(name.count('/')):70}"
          + ''.join(f'{1000 * statistics.median(times[b][name]):16.2f}' for b in BINARIES))
