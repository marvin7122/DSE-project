# E109: per binary the median over the rounds of the round medians, then per source the median of the 3 layouts.
# Usage: evaluate104.py <results/e104>
import collections, csv, statistics as s, sys
d = sys.argv[1]
names = {'old': ['packed5', 'e109-old2', 'e109-old3'], 'new': ['e109-runend', 'e109-new2', 'e109-new3']}
def rounds(threads, binary):
    per_shape = collections.defaultdict(list)
    for r in range(1, 5):
        t = collections.defaultdict(list)
        for x in csv.DictReader(open(f'{d}/shapes/shapes-{threads}threads-{binary}-round{r}.csv')):
            if x['repetition'] != '0' and x['unchained'] == 'true':
                t[x['query']].append(1000 * float(x['seconds']))
        assert len(t) == 10, (threads, binary, r, len(t))
        for q, y in t.items():
            per_shape[q].append(s.median(y))
    return {q: s.median(y) for q, y in per_shape.items()}
for threads in (1, 16):
    data = {source: [rounds(threads, name) for name in names[source]] for source in ('old', 'new')}
    print(f'== {threads} threads: shape | old median (min-max of layouts) | new median (min-max) | change | new faster in layouts | change per layout')
    for q in data['old'][0]:
        old, new = [x[q] for x in data['old']], [x[q] for x in data['new']]
        change = 100 * (s.median(new) / s.median(old) - 1)
        per = [100 * (n / o - 1) for o, n in zip(old, new)]
        print(f'  {q:28} {s.median(old):7.1f} ({min(old):.1f}-{max(old):.1f}) {s.median(new):7.1f} ({min(new):.1f}-{max(new):.1f}) {change:+6.2f} % {sum(n < o for o, n in zip(old, new))}/3  ' + ' '.join(f'{p:+.1f}' for p in per))
