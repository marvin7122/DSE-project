# E129: time per operator name of EXPLAIN ANALYZE, in milliseconds.
import json, sys, collections
for path in sys.argv[1:]:
    text = open(path).read(); tree = json.loads(text[text.index('{'):])
    t = collections.Counter()
    def walk(n):
        t[n['name'].strip()] += n.get('timing', 0) * 1000
        for c in n.get('children', []): walk(c)
    for n in tree['operator']: walk(n)
    print(path.split('/')[-1][:-5], f'total {sum(t.values()):.0f}', ' '.join(f'{k} {v:.1f}' for k, v in t.most_common(7)))
