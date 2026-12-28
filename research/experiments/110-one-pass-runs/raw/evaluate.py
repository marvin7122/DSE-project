# E110: median over the rounds of the round medians per query; ratios to the baseline. Usage: evaluate.py <dir> <rounds> <binary>...
import collections, csv, statistics as s, sys
d, rounds, binaries = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
def rounds_of(b, threads):
    out = collections.defaultdict(list)
    for r in range(1, rounds + 1):
        t = collections.defaultdict(list)
        for x in csv.DictReader(open(f'{d}/{b}-{threads}threads-round{r}.csv')):
            if x['repetition'] != '0' and x['unchained'] == 'true':
                t[x['query']].append(1000 * float(x['seconds']))
        for q, y in t.items():
            out[q].append(s.median(y))
    return out
for threads in (1, 16):
    data = {b: rounds_of(b, threads) for b in binaries}
    for q in data[binaries[0]]:
        base = s.median(data[binaries[0]][q])
        print(f'{threads:2} threads {q:7}', '  '.join(f'{b} {s.median(data[b][q]):.1f} ms ({100 * (s.median(data[b][q]) / base - 1):+.2f} %, rounds {min(data[b][q]):.1f}-{max(data[b][q]):.1f})' for b in binaries))
