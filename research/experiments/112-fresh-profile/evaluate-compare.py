# E112: per query and shape the median over rounds (both binaries pooled) of the round medians, DuckDB's join (off) and ours
# (on), and their ratio; also the spread of packed6 against its copy. Usage: evaluate-compare.py <e112/compare>
import collections, csv, statistics as s, sys
d = sys.argv[1]
for part in ('tpch', 'shapes'):
    for threads in (1, 16):
        data = collections.defaultdict(list)
        control = collections.defaultdict(lambda: collections.defaultdict(list))
        for v in ('packed6', 'packed6-control'):
            for r in (1, 2, 3):
                t = collections.defaultdict(list)
                for x in csv.DictReader(open(f'{d}/{part}/{v}-{threads}threads-round{r}.csv')):
                    if x['repetition'] != '0':
                        t[x['query'], x['unchained']].append(1000 * float(x['seconds']))
                for k, y in t.items():
                    data[k].append(s.median(y))
                    control[k][v].append(s.median(y))
        names = list(dict.fromkeys(q for q, _ in data))
        on = {q: s.median(data[q, 'true']) for q in names}
        off = {q: s.median(data[q, 'false']) for q in names}
        print(f'== {part} {threads} threads: name, DuckDB ms, ours ms, ours/DuckDB, saved ms, ours control/packed6')
        for q in names:
            c = s.median(control[q, 'true']['packed6-control']) / s.median(control[q, 'true']['packed6'])
            print(f'{q},{off[q]:.0f},{on[q]:.0f},{on[q] / off[q]:.3f},{off[q] - on[q]:+.0f},{c:.3f}')
        a, b = sum(off.values()), sum(on.values())
        print(f'total,{a:.0f},{b:.0f},{b / a:.3f},{a - b:+.0f},')
