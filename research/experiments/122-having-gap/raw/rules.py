"""E122: rules 1 to 5 from judge-tpch.txt, the summaries of query_gate and memory.csv. Usage: rules.py <directory>"""
import collections, csv, statistics as s, sys

d = sys.argv[1]
NEW, OLD = ['e122-v1', 'e122-v2', 'e122-v3'], ['packed8', 'e116-f2', 'e116-f3']

import math
print('rule 1, q18 run of its own, one layout per judge call')
estimates = collections.defaultdict(list)
layout = None
for line in open(f'{d}/judge-q18.txt'):
    f = line.split()
    if f[0] == '==':
        layout = f[1]
    elif f[0] in ('1', '16'):
        slow, lower, upper = (float(x.rstrip('%')) / 100 for x in f[4:7])
        estimates[int(f[0])].append(1 + slow)
        print(f'  {layout} {line.strip()}')
        if f[0] == '1':
            print('    whole interval below 1:', 'holds' if upper < 0 else 'FAILS')
geometric = math.prod(estimates[1]) ** (1 / 3)
print(f'  1 thread geometric mean {geometric:.4f}', 'holds' if geometric <= 0.97 else 'FAILS')
mean = s.mean(estimates[16])
print(f'  16 threads mean of the estimates {mean:.4f}', 'holds' if mean <= 1.0 else 'FAILS')
print('rule 2, TPC-H gate')
for line in open(f'{d}/judge-tpch.txt'):
    f = line.split()
    if f[0] == 'objections:' or (f[0] in ('1', '16') and f[-1] != 'within'):
        print('  ', line.strip())

totals = collections.defaultdict(dict)
for line in open(f'{d}/summary-tpch.txt'):
    f = line.split()
    if f[0] == 'total':
        totals[int(f[1])][f[3].rstrip(':')] = float(f[4])
print('rule 3, TPC-H total against packed8 (limit 1.005)')
for threads, value in sorted(totals.items()):
    median = s.median(value[b] for b in NEW)
    print(f'  {threads} threads: layouts {[value[b] for b in NEW]}, median {median:.4f}', 'holds' if median <= 1.005 else 'FAILS')

change = collections.defaultdict(dict)
for line in open(f'{d}/summary-shapes.txt'):
    f = line.split()
    if f[0] in ('1', '16'):
        change[int(f[0]), f[1]][f[2]] = 1 + float(f[5].rstrip('%')) / 100
print('rule 4, shapes: median of the new layouts / median of the old layouts (limit 1.015 and 1.03)')
worst = collections.defaultdict(list)
for (threads, shape), value in sorted(change.items()):
    ratio = s.median(value[b] for b in NEW) / s.median(value[b] for b in OLD)
    worst[threads].append((ratio, shape))
    print(f'  {threads:2} {shape:28} {ratio:.4f}', 'holds' if ratio <= (1.015 if threads == 1 else 1.03) else 'FAILS')
for threads, values in worst.items():
    print(f'  largest with {threads}: {max(values)[0]:.4f} {max(values)[1]}')

peak = collections.defaultdict(list)
for row in csv.DictReader(open(f'{d}/memory.csv')):
    peak[row['binary'], int(row['query']), int(row['threads'])].append(int(row['peak_kib']))
print('rule 5, peak memory new / old with the same padding (limit 1.04 for query 18, others only reported)')
for query in sorted({key[1] for key in peak}):
    for threads in (1, 16):
        ratios = [s.median(peak[n, query, threads]) / s.median(peak[o, query, threads]) for n, o in zip(NEW, OLD)]
        verdict = ('holds' if max(ratios) <= 1.04 else 'FAILS') if query == 18 else 'reported'
        print(f'  q{query} {threads:2} threads: {[round(r, 4) for r in ratios]}', verdict)
