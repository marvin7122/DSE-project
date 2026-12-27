# E099 bound: medians per query (median over rounds of the round medians) and the TPC-H ratio. Usage: bound_eval.py <dir> <variants...>
import csv, statistics as s, sys
d, variants = sys.argv[1], sys.argv[2:]
def load(v, r):
    t = {}
    for x in csv.DictReader(open(f'{d}/{v}-round{r}.csv')):
        if x['repetition'] != '0' and x['unchained'] == 'true': t.setdefault(x['query'], []).append(1000 * float(x['seconds']))
    return {q: s.median(y) for q, y in t.items()}
data = {v: [load(v, r) for r in range(1, 7)] for v in variants}
base = variants[0]
for q in ('tpch18', 'tpch13', 'tpch15'):
    b = s.median(x[q] for x in data[base])
    print(q, f'{b:.1f} ms', ' '.join(f'{v} {100 * (s.median(x[q] for x in data[v]) / b - 1):+.1f} %' for v in variants[1:]))
for v in variants[1:]:
    ratios = [sum(a.values()) / sum(b.values()) for a, b in zip(data[v], data[base])]
    print(f'TPC-H {v}/{base}: median {s.median(ratios):.4f} min {min(ratios):.4f} max {max(ratios):.4f}')
