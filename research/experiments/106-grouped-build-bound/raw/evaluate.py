# E106: value of a round = mean of the executions 1..30; value of a binary = median of the rounds. Usage: evaluate.py <results>
import csv, statistics as s, sys
d = sys.argv[1]
for threads in (16, 1):
    for shape in ('dense_duplicates', 'dense_skewed'):
        v = {}
        for b in ('packed4', 'e106-control', 'e106-count'):
            v[b] = [s.mean(1000 * float(x['seconds']) for x in csv.DictReader(open(f'{d}/{b}-{threads}threads-{shape}-round{r}.csv')) if x['repetition'] != '0') for r in range(1, 7)]
        base = s.median(v['packed4'])
        print(f'{threads:2} threads {shape:18}', '  '.join(f'{b} {s.median(x):.2f} ms ({100 * (s.median(x) / base - 1):+.2f} %, rounds {min(x):.2f}-{max(x):.2f})' for b, x in v.items()))
