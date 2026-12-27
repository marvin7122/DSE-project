# E095 part B: shape medians (median over rounds of per-round medians) and peak memory. Usage: evaluate_b.py <results/e095/b>
import csv, glob, statistics as s, sys
d = sys.argv[1]
for threads in (1, 16, 32):
    binaries = ['sink', 'control95', 'blocks', 'onethread', 'late']
    t = {}
    for v in binaries:
        for f in sorted(glob.glob(f'{d}/shapes/shapes-{threads}threads-{v}-round*.csv')):
            r = {}
            for x in csv.DictReader(open(f)):
                if x['repetition'] != '0' and x['unchained'] == 'true': r.setdefault(x['query'], []).append(1000 * float(x['seconds']))
            for q, y in r.items(): t.setdefault((q, v), []).append(s.median(y))
    have = [v for v in binaries if any(k[1] == v for k in t)]
    print(f'== {threads} threads: ms of blocks, change against blocks in %; rounds of dense_orders_three_columns')
    for q in dict.fromkeys(k[0] for k in t):
        b = s.median(t[q, 'blocks'])
        print(f'  {q:28}{b:7.1f}' + ''.join(f'  {v} {s.median(t[q, v]):7.1f} {100 * (s.median(t[q, v]) / b - 1):+5.1f}' for v in have if v != 'blocks'))
    for v in have:
        y = t['dense_orders_three_columns', v]
        print(f'  rounds {v:10}', ' '.join(f'{x:.0f}' for x in y))
m = {}
for x in csv.DictReader(open(f'{d}/memory.csv')): m.setdefault((x['query'], x['binary']), []).append(int(x['max_rss_kib']) / 1024)
for (q, v), y in m.items(): print(f'memory {q} {v}: {s.median(y):.0f} MiB {100 * (s.median(y) / s.median(m[q, "blocks"]) - 1):+.1f} %')
