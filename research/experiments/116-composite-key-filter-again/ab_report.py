"""E116: summary of an ab.py file. New layouts against old layouts, with a bootstrap interval over the rounds."""
import collections, csv, random, statistics as s, sys

OLD = ['packed6', 'e114-base2', 'e114-base3']
NEW = ['e114-f1', 'e114-f2', 'e114-f3']
rows = collections.defaultdict(dict)
for row in csv.DictReader(open(sys.argv[1])):
    rows[row['query'], row['binary']][int(row['round'])] = row
queries = list(dict.fromkeys(q for q, _ in rows))
random.seed(1)
for query in queries:
    binaries = [b for q, b in rows if q == query]
    rounds = sorted(rows[query, binaries[0]])
    column = lambda b, c, chosen: [float(rows[query, b][r][c]) for r in chosen]
    value = lambda b, chosen: s.median(column(b, 'median_us', chosen))
    print(f'== {query}, {len(rounds)} starts per binary')
    print(f"{'binary':16}{'median_ms':>10}{'sd_starts_%':>12}{'cold_ms':>9}{'start_ms':>9}{'Mcyc_u':>9}{'Mcyc_k':>8}"
          f"{'Minstr_u':>10}{'Minstr_k':>9}{'ctxsw':>8}{'repeats':>8}")
    for b in binaries:
        values = column(b, 'median_us', rounds)
        middle = lambda c: s.median(column(b, c, rounds))
        print(f"{b:16}{s.median(values)/1000:10.3f}{100*s.stdev(values)/s.mean(values):12.2f}{middle('cold_us')/1000:9.1f}"
              f"{middle('wall_ms'):9.0f}{middle('cycles:u')/1e6:9.0f}{middle('cycles:k')/1e6:8.0f}"
              f"{middle('instructions:u')/1e6:10.0f}{middle('instructions:k')/1e6:9.0f}{middle('context-switches'):8.0f}"
              f"{sum(column(b, 'retries', rounds)):8.0f}")
    if all(b in binaries for b in OLD + NEW):
        for column_name, label in (('median_us', 'time'), ('cycles:u', 'user cycles'), ('instructions:u', 'user instructions')):
            def ratio(chosen):
                side = lambda group: s.median(s.median(column(b, column_name, chosen)) for b in group)
                return side(NEW) / side(OLD)
            draws = sorted(ratio(random.choices(rounds, k=len(rounds))) for _ in range(2000))
            old = [s.median(column(b, column_name, rounds)) for b in OLD]
            new = [s.median(column(b, column_name, rounds)) for b in NEW]
            print(f'{label}: new/old {ratio(rounds):.4f}, 95 % interval {draws[50]:.4f} to {draws[1949]:.4f};'
                  f' spread of the old layouts {max(old)/min(old):.4f}, of the new {max(new)/min(new):.4f}')
    if 'packed6-control' in binaries:
        print(f"control/packed6 (same binary twice): {value('packed6-control', rounds) / value('packed6', rounds):.4f}")
