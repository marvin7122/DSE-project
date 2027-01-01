# E128: tables of the README. Usage: results.py <judge file> <times.csv> <coverage.csv>
# Ratios are ours (packed11) / DuckDB as query_gate judges them (20 % trimmed mean of the paired ratios, 95 % interval);
# times are medians over the rounds of the median time of a start.
import collections, csv, math, statistics as s, sys

ratios = {}
for line in open(sys.argv[1]).read().splitlines()[1:]:
    f = line.split()
    if len(f) >= 9 and f[0].isdigit():
        ratios[int(f[0]), f[1]] = (*(1 + float(x.rstrip('%')) / 100 for x in f[4:7]), int(f[3]))
times = collections.defaultdict(list)
for x in csv.DictReader(open(sys.argv[2])):
    times[int(x['threads']), x['query'], int(x['round']), x['binary']].append(float(x['microseconds']))
coverage = {x['query']: x for x in csv.DictReader(open(sys.argv[3]))}
names = [f'tpcds{n}' for n in range(1, 100)]
untouched = [q for q in names if int(coverage[q]['ours']) + int(coverage[q]['dense_aggregates']) == 0]
rounds = sorted({k[2] for k in times})


def median_ms(threads, query, binary):
    return s.median(s.median(times[threads, query, r, binary]) for r in rounds if (threads, query, r, binary) in times) / 1000


for threads in (1, 16):
    print(f'\n== {threads} threads')
    for group, queries in (('all 99', names), ('with an operator of ours', [q for q in names if q not in untouched]),
                           ('without', untouched)):
        sums = {b: [sum(s.median(times[threads, q, r, b]) for q in queries) for r in range(1, 8)]
                for b in ('duckdb', 'packed11')}
        total = s.median(o / d for d, o in zip(sums['duckdb'], sums['packed11']))
        geo = math.exp(s.mean(math.log(ratios[threads, q][0]) for q in queries))
        print(f'{group}: {len(queries)} queries, DuckDB {s.median(sums["duckdb"]) / 1000:.0f} ms, ours '
              f'{s.median(sums["packed11"]) / 1000:.0f} ms, total {total:.3f}, geometric mean {geo:.3f}')
    slower = [q for q in names if ratios[threads, q][1] > 1]
    faster = [q for q in names if ratios[threads, q][2] < 1]
    print(f'faster beyond noise {len(faster)}, slower {len(slower)}, interval holds 1 {99 - len(faster) - len(slower)}')
    for label, queries in (('slower', slower), ('above 0.95', [q for q in names if ratios[threads, q][0] > 0.95 and q not in slower]),
                           ('without operator', untouched)):
        print(f'-- {label}')
        for q in sorted(queries, key=lambda q: -ratios[threads, q][0]):
            v, lo, hi, n = ratios[threads, q]
            c = coverage[q]
            print(f'{q} {v:.3f} ({lo:.3f} to {hi:.3f}) {median_ms(threads, q, "duckdb"):.0f} / '
                  f'{median_ms(threads, q, "packed11"):.0f} ms, {c["ours"]} of {c["joins"]} joins')
    print('-- largest gains')
    for q in sorted(names, key=lambda q: median_ms(threads, q, "packed11") - median_ms(threads, q, "duckdb"))[:10]:
        print(f'{q} {ratios[threads, q][0]:.3f} {median_ms(threads, q, "duckdb"):.0f} / {median_ms(threads, q, "packed11"):.0f} ms')
    print('-- candidates for more rounds (interval holds 1, DuckDB large)')
    print(' '.join(f'{threads},{q}' for q in names if ratios[threads, q][1] <= 1 <= ratios[threads, q][2]
                   and median_ms(threads, q, 'duckdb') >= (200 if threads == 1 else 30)))
print('\n== table: query, joins ours/all, then per threads DuckDB ms, ours ms, ratio (interval)')
with open('results.csv', 'w') as out:
    out.write('query,joins,ours,threads,duckdb_ms,ours_ms,ratio,lower,upper,rounds\n')
    for q in names:
        for t in (1, 16):
            v, lo, hi, n = ratios[t, q]
            out.write(f'{q},{coverage[q]["joins"]},{coverage[q]["ours"]},{t},{median_ms(t, q, "duckdb"):.1f},'
                      f'{median_ms(t, q, "packed11"):.1f},{v:.3f},{lo:.3f},{hi:.3f},{n}\n')
