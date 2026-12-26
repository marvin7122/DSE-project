# E093, part A. Usage: eval_a.py <directory of part A>
import csv, glob, os, statistics as s, sys
d = sys.argv[1]; target = 'dense_orders_three_columns'; runs = ('a-sink', 'b-sink', 'c-sink', 'a-text', 'c-text')
def rows(f): return [x for x in csv.DictReader(open(f)) if x['query'] == target and x['unchained'] == 'true' and x['repetition'] != '0']
print('times without instruments, ms: median of all 30 repetitions (lowest to highest)')
for r in runs:
    all_rows = [rows(f'{d}/{r}-round{i}.csv') for i in range(1, 7)]
    out = []
    for k in ('real', 'user', 'sys'):
        y = [1000 * float(x[k]) for g in all_rows for x in g]
        out.append(f'{k} {s.median(y):5.0f} ({min(y):.0f}-{max(y):.0f})')
    print(f'  {r:7}', '  '.join(out))
    print('          real per repetition, one round per group:', ' | '.join(' '.join(f"{1000 * float(x['real']):.0f}" for x in g) for g in all_rows))
print('counters: median over 30 repetitions (lowest to highest); huge and rss: largest sample during the query, MiB')
events = ('page-faults', 'minor-faults', 'major-faults', 'cycles:u', 'cycles:k', 'instructions:u', 'dTLB-load-misses', 'task-clock')
for r in runs:
    values = {}
    for i in range(1, 7):
        c = f'{d}/counters/{r}-round{i}'
        for x in rows(f'{c}/times.csv'):
            rep = x['repetition']
            for k in ('real', 'user', 'sys'): values.setdefault(k, []).append(1000 * float(x[k]))
            for line in open(f'{c}/{rep}.perf'):
                p = line.strip().split(',')
                if len(p) > 4 and p[2] in events:
                    values.setdefault(p[2], []).append(float(p[0])); values.setdefault('running', []).append(float(p[4]))
            samples = [[int(v) for v in line.split()] for line in open(f'{c}/{rep}.smaps') if len(line.split()) == 2]
            values.setdefault('rss', []).append(max(v[0] for v in samples) / 1024)
            values.setdefault('huge', []).append(max(v[1] for v in samples) / 1024)
            before = dict((l.split()[0], int(l.split()[1]) / 1024) for l in open(f'{c}/{rep}.before'))
            values.setdefault('rss_before', []).append(before['Rss:']); values.setdefault('huge_before', []).append(before['AnonHugePages:'])
    print(f'  {r} (counted events ran at least {min(values.pop("running")):.0f} % of the time)')
    for k, y in values.items(): print(f'     {k:17} {s.median(y):15,.0f}  ({min(y):,.0f} - {max(y):,.0f})')
