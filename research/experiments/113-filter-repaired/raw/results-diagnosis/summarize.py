"""E113 diagnosis: medians of times.csv per binary and phase (repetition 0, or empty, only warms up)."""
import collections
import csv
import statistics
import sys

times = collections.defaultdict(list)
for row in csv.DictReader(open(f"{sys.argv[1]}/times.csv")):
    if int(row["repetition"] or 0) != 0:
        times[(row["phase"], row["binary"], int(row["round"]))].append(float(row["seconds"]))
medians = {key: statistics.median(values) for key, values in times.items()}
for phase, reference in (("total", "packed6"), ("build", "e113-tm-old"), ("probe", "e113-tm-old")):
    for binary in sorted({binary for p, binary, _ in medians if p == phase}):
        rounds = [r for p, b, r in medians if p == phase and b == binary]
        ratios = [medians[(phase, binary, r)] / medians[(phase, reference, r)] for r in rounds]
        value = statistics.median(medians[(phase, binary, r)] for r in rounds)
        print(f"{phase:5} {binary:16} {value * 1000:7.1f} ms  / {reference}: {statistics.median(ratios):.4f} "
              f"[{min(ratios):.3f} {max(ratios):.3f}]")
