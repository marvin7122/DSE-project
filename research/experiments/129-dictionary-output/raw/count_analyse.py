import json, re, sys, pathlib, collections
d = pathlib.Path(sys.argv[1])
names = [l.split('\t')[0] for l in open(d.parent / 'all.tsv')]
rows = []
for name in names:
    text = (d / f'{name}.json').read_text()
    log = (d / f'{name}.log').read_text()
    plans, runs = {}, collections.defaultdict(list)
    for line in log.splitlines():
        m = re.match(r'E129 plan id=(\d+) type=(\w+) keys=(\d+) estimate=(\d+) cols=(.*) in_tuple=(\d+) in_row=(\d+)$', line)
        if m:
            plans[m[1]] = m.groups()
        m = re.match(r'E129 run id=(\d+) build=(\d+) distinct=(\d+) matches=(\d+)', line)
        if m:
            runs[m[1]].append(tuple(int(x) for x in m.groups()[1:]))
    tree = json.loads(text[text.index('{'):] if text.lstrip().startswith('{') else text[text.index('['):])
    seen = {}
    def walk(node, ancestors):
        info = node.get('extra_info') or {}
        if isinstance(info, dict) and 'E129' in info:
            chain, child_index, consumer = [], None, 'result'
            for parent, index in reversed(ancestors):
                pname = (parent.get('operator_name') or parent.get('name') or parent.get('operator_type')).strip()
                if pname in ('PROJECTION', 'FILTER'):
                    chain.append(pname[0]); continue
                if pname in ('UNCHAINED_JOIN', 'HASH_JOIN') and index == 0:
                    chain.append('J'); continue
                consumer = pname + ('(build)' if 'JOIN' in pname and index == 1 else '')
                break
            seen[info['E129']] = (consumer, ''.join(chain))
        for i, child in enumerate(node.get('children', [])):
            walk(child, ancestors + [(node, i)])
    for root in tree['operator']:
        walk(root, [])
    for ident, p in sorted(plans.items(), key=lambda x: int(x[0])):
        _, kind, keys, estimate, cols, in_tuple, in_row = p
        columns = [c for c in cols.split(';') if c]
        values = [c for c in columns if not c.startswith('KEY:')]
        run = runs.get(ident, [])
        build = sum(r[0] for r in run); distinct = sum(r[1] for r in run); matches = sum(r[2] for r in run)
        consumer = seen.get(ident, ('?', ''))
        rows.append((name, ident, kind, int(estimate), build, distinct == build, ';'.join(values), matches, consumer[0], consumer[1], len(run)))
with open(sys.argv[2], 'w') as out:
    out.write('query,join,type,estimate,build_rows,unique,build_columns,matches,consumer,between\n')
    for r in rows:
        out.write(f'{r[0]},{r[1]},{r[2]},{r[3]},{r[4]},{"yes" if r[5] else "no"},"{r[6]}",{r[7]},{r[8]},{r[9]}\n')
        if r[10] != 1: print('runs', r[10], r[0], r[1])
inner = [r for r in rows if r[2] == 'INNER' and r[6]]
print('joins', len(rows), 'inner with build values', len(inner), 'queries', len({r[0] for r in inner}))
text = [r for r in inner if 'VARCHAR' in r[6]]
print('text joins', len(text), 'queries', len({r[0] for r in text}))
for label, sel in (('text', text), ('all', inner)):
    for lim in (2048, 20000, 131072, 1048576, 10**10):
        s = [r for r in sel if 0 < r[4] <= lim]
        q = sorted({r[0] for r in s})
        print(label, lim, len(s), len(q), ' '.join(q) if label == 'text' else '')
print(collections.Counter(c for r in inner for c in r[6].split(';')))
print(collections.Counter(r[8] for r in inner))
print('text consumers', collections.Counter(r[8] for r in text))
print('nonunique', sum(not r[5] for r in inner))
for r in rows:
    if r[0] in ('tpcds99','tpcds62','tpcds22','tpcds2','tpcds59','tpcds57','tpcds47'):
        print(r[:10])
