"""E127: paired ratios of the bound. A start's value is the median of its counted executions."""
import csv
import statistics
import sys

times_path, baseline, *candidates = sys.argv[1:]
executions = {}
with open(times_path, newline="") as file:
    for row in csv.DictReader(file):
        key = (row["query"], int(row["round"]), row["binary"])
        executions.setdefault(key, []).append(int(row["microseconds"]))
start = {key: statistics.median(times) for key, times in executions.items()}
print("query,binary,pairs,baseline_ms,median_ratio,smallest_ratio,largest_ratio")
for query in dict.fromkeys(query for query, _, _ in start):
    rounds = sorted({r for q, r, _ in start if q == query})
    base = statistics.median(start[query, r, baseline] for r in rounds)
    for candidate in candidates:
        ratios = [start[query, r, candidate] / start[query, r, baseline] for r in rounds]
        print(f"{query},{candidate},{len(ratios)},{base / 1000:.1f},{statistics.median(ratios):.3f},"
              f"{min(ratios):.3f},{max(ratios):.3f}")
