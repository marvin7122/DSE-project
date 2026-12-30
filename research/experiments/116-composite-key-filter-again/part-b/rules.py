"""E116 part B: rules 3, 4 and 5 from the summaries of query_gate and memory.csv. Usage: rules.py <directory>"""
import collections, csv, statistics as s, sys

d = sys.argv[1]
NEW, OLD = ['e116-f1', 'e116-f2', 'e116-f3'], ['packed7', 'e116-base2', 'e116-base3']

totals = collections.defaultdict(dict)
for line in open(f'{d}/summary-tpch.txt'):
    f = line.split()
    if f[0] == 'total':
        totals[int(f[1])][f[3].rstrip(':')] = float(f[4])
print('rule 3, TPC-H total against packed7 (limit 1.00)')
for threads, value in sorted(totals.items()):
    median = s.median(value[b] for b in NEW)
    print(f'  {threads} threads: layouts {[value[b] for b in NEW]}, median {median:.4f}', 'holds' if median <= 1.0 else 'FAILS')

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
print('rule 5, peak memory new / old with the same padding (limit 1.04)')
for query in (9, 20):
    for threads in (1, 16):
        ratios = [s.median(peak[n, query, threads]) / s.median(peak[o, query, threads]) for n, o in zip(NEW, OLD)]
        print(f'  q{query} {threads:2} threads: {[round(r, 4) for r in ratios]}', 'holds' if max(ratios) <= 1.04 else 'FAILS')
