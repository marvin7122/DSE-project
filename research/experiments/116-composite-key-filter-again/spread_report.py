"""E116: one line per condition of spread.py."""
import collections, csv, statistics as s, sys

data = collections.defaultdict(lambda: collections.defaultdict(list))
for row in csv.DictReader(open(sys.argv[1])):
    data[row['condition']][int(row['round']), row['kind']].append(float(row['value']))
print('condition      median_ms  sd_starts_%  min..max_ms  sd_within_%  cold_ms  GHz  cpus  ctxsw  migr  faults (per exec)')
for name, values in data.items():
    rounds = sorted({r for r, _ in values})
    medians = [s.median(values[r, 'sample']) for r in rounds]
    within = s.median(s.stdev(values[r, 'sample']) / s.mean(values[r, 'sample']) for r in rounds)
    executions = len(values[rounds[0], 'sample']) + 1
    mean = lambda kind: s.mean(values[r, kind][0] for r in rounds)
    ghz = s.mean(values[r, 'cycles'][0] / (values[r, 'task-clock'][0] * 1e6) for r in rounds)
    cpus = s.mean(values[r, 'task-clock'][0] * 1000 / (sum(values[r, 'sample']) + values[r, 'cold'][0]) for r in rounds)
    print(f"{name:14} {s.median(medians)/1000:9.2f} {100*s.stdev(medians)/s.mean(medians):10.2f}"
          f"  {min(medians)/1000:.2f}..{max(medians)/1000:.2f} {100*within:8.2f}"
          f" {s.median(values[r, 'cold'][0] for r in rounds)/1000:8.1f} {ghz:5.2f} {cpus:5.1f}"
          f" {mean('context-switches')/executions:7.0f} {mean('cpu-migrations')/executions:6.1f}"
          f" {mean('page-faults')/executions:7.0f}")
    if (rounds[0], 'system_busy_ms') in values:
        other = [values[r, 'system_busy_ms'][0] - values[r, 'task-clock'][0] for r in rounds]
        print(f"{'':14} other processes: median {s.median(other):.0f} ms, max {max(other):.0f} ms per start;"
              f" correlation with the start median {s.correlation(other, medians):.2f}")
