# E128: the five longest operators of both sides (EXPLAIN ANALYZE, 1 thread), and the time of DuckDB's joins that stay in
# our plans, by what blocks them. Usage: operator_times.py <prof/analyze folder>
import collections, json, pathlib, re, sys

folder = pathlib.Path(sys.argv[1])
source = (pathlib.Path(__file__).parent / 'coverage.py').read_text()
shared = {'re': re, 'json': json, 'collections': collections}
exec(source[source.index('# Key columns'):source.index('rows, by_blockers')], shared)


def walk(node):
    yield node
    for child in node.get('children', node.get('operator', [])):
        yield from walk(child)


def nodes(query, side):
    text = (folder / f'tpcds{query}-{side}.txt').read_text()
    return [n for n in walk(json.loads(text[text.index('{'):])) if n.get('name')]


for query in (5, 75, 78, 69, 14, 99, 2, 22, 59):
    for side in ('duckdb', 'ours'):
        rows = sorted(((1000 * float(n['timing']), n['name'], n.get('extra_info', {}).get('Join Type', ''),
                        str(n.get('extra_info', {}).get('Conditions', ''))[:60]) for n in nodes(query, side)), reverse=True)
        print(f'tpcds{query} {side}: {sum(r[0] for r in rows):.0f} ms;',
              '; '.join(f'{r[0]:.0f} {r[1]} {r[2]} {r[3]}'.strip() for r in rows[:5]))
total, ours, blocked = 0.0, 0.0, collections.defaultdict(collections.Counter)
for query in range(1, 100):
    for node in nodes(query, 'ours'):
        milliseconds = 1000 * float(node['timing'])
        total += milliseconds
        ours += milliseconds if node['name'] == 'UNCHAINED_JOIN' else 0
        if node['name'] in ('HASH_JOIN', 'NESTED_LOOP_JOIN') and 'Join Type' in node['extra_info']:
            blocked[' + '.join(shared['blockers'](query, node))][query] += milliseconds
print(f'all operators of ours: {total:.0f} ms, our joins {ours:.0f} ms, other joins '
      f'{sum(sum(c.values()) for c in blocked.values()):.0f} ms')
for why, by_query in sorted(blocked.items(), key=lambda item: -sum(item[1].values())):
    print(f'{sum(by_query.values()):.0f} ms {why}:', ' '.join(f'q{q}={v:.0f}' for q, v in by_query.most_common(4)))
