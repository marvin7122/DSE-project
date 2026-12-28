"""E112: medians of run_total.sh files <binary>-<N>threads-round<r>.csv (executions 1..5, median over rounds)."""
import collections, csv, pathlib, re, statistics, sys

runs = collections.defaultdict(lambda: collections.defaultdict(list))
for path in pathlib.Path(sys.argv[1]).glob('*threads-round*.csv'):
    binary, threads = re.match(r'(.*)-(\d+)threads-round', path.name).groups()
    values = collections.defaultdict(list)
    for row in csv.DictReader(path.open()):
        if row['repetition'] != '0':
            values[row['query'], row['unchained']].append(float(row['seconds']) * 1000)
    for (query, setting), seconds in values.items():
        runs[int(threads), query, setting][binary].append(statistics.median(seconds))

binaries = sorted({b for by in runs.values() for b in by if b != 'packed6'})
for threads in sorted({k[0] for k in runs}):
    queries = sorted({k[1] for k in runs if k[0] == threads}, key=lambda q: int(q[4:]))
    total = collections.defaultdict(float)
    print(f'{threads} threads: query, DuckDB ms, packed6 ms, then every other binary / packed6')
    for q in queries:
        by = {b: statistics.median(v) for b, v in runs[threads, q, 'true'].items()}
        duck = statistics.median(runs[threads, q, 'false']['packed6'])
        for b, v in by.items():
            total[b] += v
        total['duckdb'] += duck
        total['best'] += min(v for b, v in by.items() if b != 'packed6-control')
        print(f'{q:7} {duck:8.1f} {by["packed6"]:8.1f}', ' '.join(f'{b} {by[b] / by["packed6"]:.3f}' for b in binaries))
    print('total', {b: round(v, 1) for b, v in total.items()})
