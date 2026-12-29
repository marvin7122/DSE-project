"""E114: ratios of the new source to the baseline per code layout, and to the control, from measure.sh.

Usage: evaluate.py <result directory> [<further directory of the same kind>...]
A value is the median of the executions after the first of one start, then of the rounds."""
import collections, csv, pathlib, re, statistics, sys

rounds = collections.defaultdict(list)
for directory in sys.argv[1:]:
    for path in pathlib.Path(directory).glob('*threads-round*.csv'):
        binary, threads = re.match(r'(.*)-(\d+)threads-round', path.name).groups()
        values = collections.defaultdict(list)
        for row in csv.DictReader(path.open()):
            if row['repetition'] != '0':
                values[row['query'], row['unchained']].append(float(row['seconds']) * 1000)
        for (query, setting), seconds in values.items():
            rounds[int(threads), query, setting, binary].append(statistics.median(seconds))


def natural(name):
    return [int(t) if t.isdigit() else t for t in re.split(r'(\d+)', name)]


layouts = [('packed6', 'e114-new1'), ('e114-base2', 'e114-new2'), ('e114-base3', 'e114-new3')]
for threads in sorted({k[0] for k in rounds}):
    queries = sorted({k[1] for k in rounds if k[0] == threads}, key=natural)
    present = [(b, n) for b, n in layouts if (threads, queries[0], 'true', n) in rounds]
    value = {(q, b): statistics.median(v) for (t, q, s, b), v in rounds.items() if t == threads and s == 'true'}
    print(f'{threads} threads: name, DuckDB ms, packed6 ms, control/packed6, new/base per layout, median, new/control')
    for q in queries:
        ratios = [value[q, n] / value[q, b] for b, n in present]
        new = statistics.median(value[q, n] for _, n in present)
        duckdb = statistics.median(rounds[threads, q, 'false', 'packed6'])
        print(f'{q:28} {duckdb:8.1f} {value[q, "packed6"]:8.1f} {value[q, "packed6-control"] / value[q, "packed6"]:.3f}  '
              + ' '.join(f'{x:.3f}' for x in ratios)
              + f'  {statistics.median(ratios):.3f}  {new / value[q, "packed6-control"]:.3f}')
    total = {b: sum(value[q, b] for q in queries) for b in {k[3] for k in rounds if k[0] == threads}}
    ratios = [total[n] / total[b] for b, n in present]
    print('total', ' '.join(f'{x:.3f}' for x in ratios), f' median {statistics.median(ratios):.3f}',
          f' new/control {statistics.median(total[n] for _, n in present) / total["packed6-control"]:.3f}',
          {b: round(v, 1) for b, v in sorted(total.items())})
