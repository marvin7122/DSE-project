# E129: peak memory per query and number of threads, median of 3 runs, relative to packed11.
import csv, collections, statistics as s, sys
d = collections.defaultdict(list)
for r in csv.DictReader(open(sys.argv[1])):
    d[r['query'], int(r['threads']), r['binary']].append(int(r['kilobytes']))
m = {k: s.median(v) for k, v in d.items()}
for t in (1, 16):
    for b in ('e129-a', 'e129-b', 'e129-r1', 'e129-r2'):
        rel = sorted((m[q, t, b] / m[q, t, 'packed11'] - 1, q, m[q, t, 'packed11'] / 1024, m[q, t, b] / 1024)
                     for q, tt, bb in m if tt == t and bb == b)
        print(f'{t} threads {b}: median {100 * s.median(x[0] for x in rel):+.1f} %, over +5 %: {sum(x[0] > .05 for x in rel)}; '
              f'largest ' + ', '.join(f'{x[1]} {100 * x[0]:+.0f} % ({x[2]:.0f} to {x[3]:.0f} MiB)' for x in rel[::-1][:4])
              + f'; smallest {rel[0][1]} {100 * rel[0][0]:+.0f} %')
