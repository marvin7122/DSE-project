"""Apply the rules of E120's stage 1 to the judged queries and the peak memory.

Usage: analyze.py <directory with judge.txt and memory.csv>
"""
import csv
import math
import statistics
import sys

directory = sys.argv[1]
ratios = {}  # (group, threads) -> {query: (ratio, verdict)}
for line in open(directory + "/judge.txt"):
    fields = line.split()
    if len(fields) < 9 or not fields[0].isdigit():
        continue
    threads, query, limit, verdict = int(fields[0]), fields[1], fields[7], fields[8]
    if fields[4] == "-":
        raise SystemExit(f"no estimate: {line.strip()}")
    group = {"3%": "a", "5%": "b"}[limit]
    ratios.setdefault((group, threads), {})[query] = (1 + float(fields[4].rstrip("%")) / 100, verdict)

count = sum(len(of_group) for of_group in ratios.values())
passed = count == 88
print(f"queries judged: {count} (expected 88)")
for (group, threads), of_group in sorted(ratios.items()):
    mean_limit = 0.90 if group == "a" else 1.02
    mean = math.exp(statistics.fmean(math.log(ratio) for ratio, _ in of_group.values()))
    objections = [query for query, (_, verdict) in of_group.items() if verdict != "within"]
    passed = passed and mean <= mean_limit and not objections
    print(f"({group}) threads={threads}: {len(of_group)} queries, geometric mean {mean:.3f} (limit {mean_limit}), "
          f"{len(objections)} over their limit or without a verdict: {objections}")

memory = {}
for row in csv.DictReader(open(directory + "/memory.csv")):
    case = (row["columns"], row["buckets"], row["rows"], row["match"], row["threads"])
    memory.setdefault(case, {}).setdefault(row["binary"], []).append(int(row["max_rss_kib"]))
worst, case = max((statistics.median(of["e119-r1"]) / statistics.median(of["e116-f1"]), case)
                  for case, of in memory.items())
passed = passed and len(memory) == 64 and worst <= 1.04
print(f"(c) largest peak memory ratio {worst:.3f} (limit 1.04) in {case}, {len(memory)} cases (expected 64)")
print("stage 1 holds" if passed else "stage 1 FAILS")
