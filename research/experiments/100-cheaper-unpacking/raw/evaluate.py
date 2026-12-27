# E100: shape medians (median over rounds of per-round medians) and peak memory. Usage: evaluate.py <e100/results>
import csv, glob, statistics as s, sys
d = sys.argv[1]
for threads in (1, 16):
    t = {}
    for v in ('packed4', 'control99', 'unpack'):
        for f in sorted(glob.glob(f'{d}/shapes/shapes-{threads}threads-{v}-round*.csv')):
            r = {}
            for x in csv.DictReader(open(f)):
                if x['repetition'] != '0' and x['unchained'] == 'true': r.setdefault(x['query'], []).append(1000 * float(x['seconds']))
            for q, y in r.items(): t.setdefault((q, v), []).append(s.median(y))
    print(f'== {threads} threads: ms of packed4, change against packed4 in %; rounds of the shapes with a claim')
    for q in dict.fromkeys(k[0] for k in t):
        b = s.median(t[q, 'packed4'])
        print(f'  {q:28}{b:7.1f}' + ''.join(f'  {v} {s.median(t[q, v]):7.1f} {100 * (s.median(t[q, v]) / b - 1):+5.1f}' for v in ('control99', 'unpack')))
    for q in ('sparse_three_columns', 'dense_orders_three_columns'):
        for v in ('packed4', 'control99', 'unpack'):
            print(f'  rounds {q} {v:10}', ' '.join(f'{x:.0f}' for x in t[q, v]))
m = {}
for x in csv.DictReader(open(f'{d}/memory.csv')): m.setdefault((x['query'], x['binary']), []).append(int(x['max_rss_kib']) / 1024)
for (q, v), y in m.items(): print(f'memory {q} {v}: {s.median(y):.0f} MiB {100 * (s.median(y) / s.median(m[q, "packed4"]) - 1):+.1f} %')
