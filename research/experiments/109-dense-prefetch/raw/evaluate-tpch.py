# E109: TPC-H ratios to packed5, sums of the per-query medians of the extension, paired by round. Usage: <directory> <rounds>
import csv, statistics as s, sys
d, rounds = sys.argv[1], int(sys.argv[2])
def total(v, threads, r):
    t = {}
    for x in csv.DictReader(open(f'{d}/{v}-{threads}threads-round{r}.csv')):
        if x['repetition'] != '0' and x['unchained'] == 'true':
            t.setdefault(x['query'], []).append(float(x['seconds']))
    assert len(t) == 22, (v, r, len(t))
    return sum(s.median(y) for y in t.values())
for threads in (16, 1):
    for v in ('packed5-control', 'e109-runend'):
        y = [total(v, threads, r) / total('packed5', threads, r) for r in range(1, rounds + 1)]
        print(f'{threads} threads {v}/packed5: median {s.median(y):.4f} min {min(y):.4f} max {max(y):.4f}')
