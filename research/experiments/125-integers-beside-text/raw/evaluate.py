#!/usr/bin/env python3
"""E125: the paired ratios throwaway / baseline of the bound. Usage: evaluate.py <directory with the csv files> <baseline> <candidate>."""
import csv
import statistics
import sys

directory, BASELINE, CANDIDATE = sys.argv[1:4]


def read(name):
    with open(f"{directory}/{name}", newline="") as file:
        return list(csv.DictReader(file))


warm = {}
for row in read("times.csv"):
    key = (int(row["threads"]), row["query"], int(row["round"]), row["binary"])
    warm.setdefault(key, []).append(int(row["microseconds"]))
assert all(len(times) == 3 for times in warm.values()), "every start has 3 warm executions"
start = {key: statistics.median(times) for key, times in warm.items()}

print("threads,query,pairs,baseline_ms,median_ratio,smallest_ratio,largest_ratio")
queries = dict.fromkeys((threads, query) for threads, query, _, _ in start)
for threads, query in queries:
    rounds = sorted({r for t, q, r, _ in start if (t, q) == (threads, query)})
    ratios = [start[threads, query, r, CANDIDATE] / start[threads, query, r, BASELINE] for r in rounds]
    baseline = statistics.median(start[threads, query, r, BASELINE] for r in rounds)
    print(f"{threads},{query},{len(ratios)},{baseline / 1000:.1f},{statistics.median(ratios):.3f},"
          f"{min(ratios):.3f},{max(ratios):.3f}")

counters = {(int(r["threads"]), r["query"], int(r["round"]), r["binary"]):
            (int(r["instructions"]), int(r["cycles"])) for r in read("counters.csv")}
print("threads,query,counter,baseline,candidate,median_ratio,smallest_ratio,largest_ratio (whole start)")
for threads, query in queries:
    if query != "dense_three_columns":
        continue
    rounds = sorted({r for t, q, r, _ in counters if (t, q) == (threads, query)})
    for index, counter in enumerate(("instructions", "cycles")):
        pairs = [tuple(counters[threads, query, r, b][index] for b in (BASELINE, CANDIDATE)) for r in rounds]
        ratios = [candidate / baseline for baseline, candidate in pairs]
        print(f"{threads},{query},{counter},{statistics.median(p[0] for p in pairs):.0f},"
              f"{statistics.median(p[1] for p in pairs):.0f},{statistics.median(ratios):.3f},"
              f"{min(ratios):.3f},{max(ratios):.3f}")
