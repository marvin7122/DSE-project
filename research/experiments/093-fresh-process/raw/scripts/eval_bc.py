# E093, parts B and C. Usage: eval_bc.py <directory with shapes-*.csv>
import csv, glob, statistics as s, sys
d = sys.argv[1]; text_shapes = ('sparse_text', 'dense_three_columns')
def rounds(threads, v):
    per = {}
    for i in range(1, 7):
        t = {}
        for x in csv.DictReader(open(f'{d}/shapes-{threads}threads-{v}-round{i}.csv')):
            if x['repetition'] != '0' and x['unchained'] == 'true': t.setdefault(x['query'], []).append(1000 * float(x['seconds']))
        for q, y in t.items(): per.setdefault(q, []).append(s.median(y))
    return per
for threads, versions in ((1, ('sink', 'control', 'stable', 'stable-text')), (16, ('sink', 'control', 'stable'))):
    t = {v: rounds(threads, v) for v in versions}; names = list(t['sink'])
    pairs = [('control', 'sink'), ('stable', 'sink')] + ([('stable-text', 'stable')] if threads == 1 else [])
    print(f'{threads} thread(s): median over rounds of the per-round medians, ms, and change in %')
    print(f"  {'shape':27}", *(f'{v:>11}' for v in versions), *(f'{a}/{b}'.rjust(20) for a, b in pairs))
    largest = {}
    for q in names:
        m = {v: s.median(t[v][q]) for v in versions}; changes = {p: 100 * (m[p[0]] / m[p[1]] - 1) for p in pairs}
        for p, c in changes.items():
            if not (p[0] == 'stable-text' and q in text_shapes) and abs(c) >= abs(largest.get(p, (0, ''))[0]): largest[p] = (c, q)
        print(f'  {q:27}', *(f'{m[v]:11.0f}' for v in versions), *(f'{changes[p]:+20.1f}' for p in pairs))
    for p, (c, q) in largest.items(): print(f'  largest difference {p[0]}/{p[1]}: {c:+.1f} % ({q})' + (' without the text shapes' if p[0] == 'stable-text' else ''))
    print(f'  slowest change of stable against sink: {max(100 * (s.median(t["stable"][q]) / s.median(t["sink"][q]) - 1) for q in names):+.1f} %')
    print('  per-round medians')
    for q in names: print(f'    {q:27}', ' | '.join(f"{v} {'/'.join(f'{x:.0f}' for x in t[v][q])}" for v in versions))
