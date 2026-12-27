# E098: times of parts 1c, 1d, 2a and 2b. Usage: analyze_times.py <results/e098>
import collections, csv, glob, json, os, statistics as s, sys

d = sys.argv[1]


def read(path, setting='true'):
    """Median of the repetitions 1.. per query, in ms."""
    t = collections.defaultdict(list)
    for x in csv.DictReader(open(path)):
        if x['repetition'] != '0' and x['unchained'] == setting:
            t[x['query']].append(1000 * float(x['seconds']))
    assert t, path
    return {k: s.median(v) for k, v in t.items()}


def queries():
    print('## per query, ms: settings off, on, on/off')
    for threads, rounds in ((16, 3), (1, 1)):
        off, on = collections.defaultdict(list), collections.defaultdict(list)
        for r in range(1, rounds + 1):
            p = f'{d}/times/both-{threads}threads-round{r}.csv'
            for k, v in read(p, 'false').items():
                off[k].append(v)
            for k, v in read(p, 'true').items():
                on[k].append(v)
        print(f'threads {threads}')
        for n in range(1, 23):
            k = f'tpch{n}'
            a, b = s.median(off[k]), s.median(on[k])
            print(f'q{n},{threads},{a:.0f},{b:.0f},{b / a:.3f},{b - a:+.0f}')
        a, b = (sum(s.median(x[k]) for k in x) for x in (off, on))
        print(f'total,{threads},{a:.0f},{b:.0f},{b / a:.3f},{b - a:+.0f}')


def operators(node, out):
    """(name, seconds, rows out, extra_info, rows of the children) of every operator of a JSON profile."""
    out.append((node['name'].strip(), node.get('timing', 0.0), node.get('intermediate_rows', 0), node.get('extra_info', {}),
                [c.get('intermediate_rows', 0) for c in node.get('children', [])]))
    for c in node.get('children', []):
        operators(c, out)


OURS = ('UNCHAINED', 'DENSE')


def explain():
    print('## operators (1 thread): query,setting,operator,ms,rows out,rows of the children,join type')
    totals, shares = collections.defaultdict(float), []
    for n in range(1, 23):
        for setting in ('true', 'false'):
            out = []
            for root in json.load(open(f'{d}/explain/tpch{n}-{setting}.json'))['operator']:
                operators(root, out)
            for name, seconds, rows, info, children in out:
                totals[setting, name] += 1000 * seconds
                if any(w in name.upper() for w in ('JOIN', 'GROUP', 'AGGREGATE', 'CROSS') + OURS):
                    kind = info.get('Join Type', '') if isinstance(info, dict) else ''
                    print(f'q{n},{setting},{name},{1000 * seconds:.1f},{rows},{"/".join(map(str, children))},{kind}')
            if setting == 'true':
                ms = 1000 * sum(x[1] for x in out)
                ours = 1000 * sum(x[1] for x in out if any(w in x[0].upper() for w in OURS))
                shares.append(f'q{n},{ms:.0f},{ours:.0f},{100 * ours / ms:.0f}')
    print('## operators of the settings-on profile: query, ms of all operators, ms of ours, % ours')
    print('\n'.join(shares))
    print('## operator totals over the 22 queries, ms')
    for (setting, name), ms in sorted(totals.items(), key=lambda x: (x[0][0], -x[1])):
        print(f'{setting},{name},{ms:.0f}')


def paired(folder, pattern, variants, base, rounds, label):
    """Ratio to `base`, paired by round: median (min to max)."""
    tables = {v: [read(f'{folder}/{pattern.format(v=v, r=r)}') for r in range(1, rounds + 1)] for v in variants}
    names = list(tables[base][0])
    if 'tpch1' in names:
        rows = {'TPC-H total': {v: [sum(t.values()) for t in tables[v]] for v in variants}}
        rows.update({k: {v: [t[k] for t in tables[v]] for v in variants} for k in names})
    else:
        rows = {k: {v: [t[k] for t in tables[v]] for v in variants} for k in names}
    print(f'### {label}: ms of {base}; ratio of ' + ', '.join(v for v in variants if v != base))
    for k, x in rows.items():
        cells = []
        for v in variants:
            if v != base:
                q = [a / b for a, b in zip(x[v], x[base])]
                cells.append(f'{s.median(q):.3f} ({min(q):.3f}-{max(q):.3f})')
        print(f'{k},{s.median(x[base]):.1f},' + ','.join(cells))


queries()
explain()
print('## part 2a')
for threads, variants in ((16, ('plain', 'shim', 'glibc', 'both')), (1, ('plain', 'both'))):
    paired(f'{d}/huge/shapes', '{v}-' + f'{threads}threads-round' + '{r}.csv', variants, 'plain', 6, f'shapes {threads} threads')
paired(f'{d}/huge/tpch', '{v}-16threads-round{r}.csv', ('plain', 'shim', 'glibc', 'both'), 'plain', 6, 'TPC-H 16 threads')
print('## part 2a memory: query,variant: largest AnonHugePages MiB, median peak RSS MiB')
m = collections.defaultdict(list)
for x in csv.DictReader(open(f'{d}/memory.csv')):
    m[x['query'], x['variant']].append((int(x['max_anon_huge_kib']) / 1024, int(x['max_rss_kib']) / 1024))
for (q, v), x in sorted(m.items()):
    print(f'{q},{v},{s.median(a for a, _ in x):.0f},{s.median(b for _, b in x):.0f}')
print('## part 2b')
for kind in ('shapes', 'tpch'):
    paired(f'{d}/l3/{kind}', '{v}-round{r}.csv', ('splitl3', 'onel3', 'plain'), 'splitl3', 6, f'{kind}: 4+4 as base, one L3 (8 threads), plain (16 threads)')
