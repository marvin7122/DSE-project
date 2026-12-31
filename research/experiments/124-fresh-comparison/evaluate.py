# E124: print the tables of the README from raw/. Ratios are ours (packed10) / DuckDB: per query as judged by
# query_gate (raw/judge-more.txt replaces the queries that were measured again), totals per group as `query_gate
# summary` computes them (median over the rounds of the ratio of the summed query times), peak memory as medians.
import collections, csv, statistics as s, pathlib

raw = pathlib.Path(__file__).parent / 'raw'


def judged(name):
    rows = {}
    for line in (raw / name).read_text().splitlines()[1:]:
        fields = line.split()
        if len(fields) >= 9 and fields[0].isdigit():
            change, lower, upper = (1 + float(x.rstrip('%')) / 100 for x in fields[4:7])
            rows[int(fields[0]), fields[1]] = (change, lower, upper, int(fields[3]), fields[8])
    return rows


ratios = judged('judge-packed10.txt') | judged('judge-more.txt')
times = collections.defaultdict(list)
for x in csv.DictReader(open(raw / 'main/times.csv')):
    times[int(x['threads']), x['query'], int(x['round']), x['binary']].append(float(x['microseconds']))
memory = collections.defaultdict(list)
for x in csv.DictReader(open(raw / 'memory.csv')):
    memory[x['query'], int(x['threads']), x['binary']].append(int(x['peak_kib']) / 1024)
names = [f'tpch{n}' for n in range(1, 23)]
shapes = sorted({q for _, q in ratios if not q.startswith('tpch')})
for threads in (1, 16):
    print(f'\n### {threads} thread{"s" if threads > 1 else ""}\n')
    print('| Query | DuckDB ms | Ours ms | Ours / DuckDB (95 %) | Rounds | Peak MiB DuckDB / ours |')
    print('|---|---|---|---|---|---|')
    for q in names + shapes:
        value, lower, upper, rounds, verdict = ratios[threads, q]
        assert verdict in ('within', 'over'), (threads, q, verdict)
        ms = [s.median(s.median(v) for k, v in times.items() if k[0] == threads and k[1] == q and k[3] == b) / 1000
              for b in ('duckdb', 'packed10')]
        mib = [s.median(memory[q, threads, b]) for b in ('duckdb', 'packed10')]
        print(f'| {q} | {ms[0]:.0f} | {ms[1]:.0f} | {value:.3f} ({lower:.3f} to {upper:.3f}) | {rounds} | '
              f'{mib[0]:.0f} / {mib[1]:.0f} |')
    for group, queries in (('TPC-H total', names), ('Shapes total', shapes)):
        out = []
        for binary in ('duckdb', 'packed10', 'packed10-control'):
            out.append([sum(s.median(times[threads, q, r, binary]) for q in queries) for r in range(1, 21)])
        total = s.median(o / d for d, o in zip(out[0], out[1]))
        copy = s.median(o / d for d, o in zip(out[0], out[2]))
        print(f'| **{group}** | {s.median(out[0]) / 1000:.0f} | {s.median(out[1]) / 1000:.0f} | **{total:.3f}** '
              f'(copy {copy:.3f}) | 20 | |')
