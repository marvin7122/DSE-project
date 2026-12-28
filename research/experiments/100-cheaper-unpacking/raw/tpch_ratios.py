# E100: TPC-H ratios to `packed4`, sums of the per-query medians of the extension, paired by round.
# Usage: tpch_ratios.py <directory> <threads> <rounds>
import csv, statistics as s, sys
d, threads, rounds = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
def total(v, r):
    t = {}
    for x in csv.DictReader(open(f'{d}/both-{threads}threads-{v}-round{r}.csv')):
        if x['repetition'] != '0' and x['unchained'] == 'true': t.setdefault(x['query'], []).append(float(x['seconds']))
    assert len(t) == 22, (v, r, len(t))
    return sum(s.median(y) for y in t.values())
ratios = {v: [total(v, r) / total('packed4', r) for r in range(1, rounds + 1)] for v in ('control99', 'unpack')}
for v, y in ratios.items(): print(f'{threads} threads {v}/packed4: median {s.median(y):.4f} min {min(y):.4f} max {max(y):.4f}')
print('valid' if 0.99 <= s.median(ratios['control99']) <= 1.01 else 'not valid: the control is outside of 0.99 to 1.01')
