# E094: shapes, page faults and memory. Usage: eval.py <directory with shapes/, faults.csv and memory.csv>
import csv, statistics as s, sys
d = sys.argv[1]; versions = ('sink', 'control', 'blocks')
def rounds(threads, v):
    per = {}
    for i in range(1, 7):
        t = {}
        for x in csv.DictReader(open(f'{d}/shapes/shapes-{threads}threads-{v}-round{i}.csv')):
            if x['repetition'] != '0' and x['unchained'] == 'true': t.setdefault(x['query'], []).append(1000 * float(x['seconds']))
        for q, y in t.items(): per.setdefault(q, []).append(s.median(y))
    return per
for threads, limit in ((1, 3), (16, 5)):
    t = {v: rounds(threads, v) for v in versions}
    print(f'{threads} thread(s), median over rounds of the per-round medians in ms, change to sink in %, limit of rule (b)')
    for q in t['sink']:
        m = {v: s.median(t[v][q]) for v in versions}; control, blocks = (100 * (m[v] / m['sink'] - 1) for v in ('control', 'blocks'))
        allowed = max(limit, abs(control))
        print(f"  {q:27} {m['sink']:6.0f} {m['control']:6.0f} {m['blocks']:6.0f}  control {control:+5.1f}  blocks {blocks:+5.1f}  limit {allowed:4.1f}{'  FAILS' if blocks > allowed else ''}")
    for q in t['sink']: print(f'    {q:27}', ' | '.join(f"{v} {'/'.join(f'{x:.0f}' for x in t[v][q])}" for v in versions))
    q = 'dense_orders_three_columns'
    print(f'  (a) every round of blocks below every round of sink ({q}): {max(t["blocks"][q]) < min(t["sink"][q])}')
faults = {}
for x in csv.DictReader(open(f'{d}/faults.csv')): faults.setdefault((x['shape'], x['binary']), []).append(int(x['page_faults']))
print('page faults per execution, 1 thread: median (lowest - highest) of 30')
for k, y in faults.items(): print(f'  {k[0]:27} {k[1]:7} {s.median(y):9,.0f} ({min(y):,} - {max(y):,})')
memory = {}
for x in csv.DictReader(open(f'{d}/memory.csv')): memory.setdefault((x['query'], x['binary']), []).append(int(x['max_rss_kib']) / 1024)
print('maximum resident set, 16 threads, MiB: median (lowest - highest) of 5, change of the median to sink')
for k, y in memory.items():
    print(f'  {k[0]:27} {k[1]:7} {s.median(y):7.0f} ({min(y):.0f} - {max(y):.0f}) {100 * (s.median(y) / s.median(memory[k[0], "sink"]) - 1):+5.1f} %')
