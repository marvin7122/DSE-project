"""Evaluate the timing and memory rules of E125 (README, "Rules") from the files of e125/final.

Usage: rules.py <directory>
"""
import csv
import re
import statistics
import sys

directory = sys.argv[1]
LAYOUTS = ("e125-r1", "e125-r2", "e125-r3")


def judged(path):
    """Return (layout or '', threads, query) -> (slowdown, lower, upper, verdict) and the objection lines."""
    verdicts, objections, layout = {}, [], ""
    for line in open(f"{directory}/{path}"):
        part = line.split()
        if line.startswith("== "):
            layout = part[1]
        elif line.startswith("objections:"):
            objections.append(line.strip())
        elif part and part[0] in ("1", "16"):
            percent = [float(value.rstrip("%")) for value in part[4:7]]
            verdicts[layout, int(part[0]), part[1]] = (*percent, " ".join(part[8:]), int(part[3]))
    return verdicts, objections


print("== rule 1: dense_three_columns, upper end of the ratio at most 0.85 in each layout")
shapes, _ = judged("judge-shapes.txt")
rule1 = True
for layout in LAYOUTS:
    for threads in (1, 16):
        slowdown, lower, upper, _, rounds = shapes[layout, threads, "dense_three_columns"]
        holds = 1 + upper / 100 <= 0.85
        rule1 &= holds
        print(f"{layout} {threads}: ratio {1 + slowdown / 100:.4f} ({1 + lower / 100:.4f} to {1 + upper / 100:.4f}), "
              f"{rounds} rounds, {'holds' if holds else 'BROKEN'}")

print("== rule 2: the other shapes, median of the layouts at most 1.015 / 1.03")
change = {}
for line in open(f"{directory}/summary-shapes.txt"):
    part = line.split()
    if len(part) == 6 and part[0] in ("1", "16"):
        change[int(part[0]), part[1], part[2]] = 1 + float(part[5].rstrip("%")) / 100
rule2 = True
queries = sorted({(threads, query) for threads, query, _ in change if query != "dense_three_columns"})
assert len(queries) == 18, queries
for threads, query in queries:
    median = statistics.median(change[threads, query, layout] for layout in LAYOUTS)
    holds = median <= (1.015 if threads == 1 else 1.03)
    rule2 &= holds
    each = " ".join(f"{change[threads, query, layout]:.4f}" for layout in LAYOUTS)
    print(f"{threads} {query}: {median:.4f} (layouts {each}; control {change[threads, query, 'packed10-control']:.4f}) "
          f"{'holds' if holds else 'BROKEN'}")

print("== rule 3: TPC-H per-query gate")
tpch, objections = judged("judge-tpch.txt")
others = [(key, value) for key, value in tpch.items() if value[3] != "within"]
rule3 = len(tpch) == 44 and not others
largest = max(tpch.items(), key=lambda item: item[1][0])
print(f"{len(tpch)} verdicts, {objections}; largest estimate {largest[0][2]} with {largest[0][1]} threads: "
      f"{largest[1][0]:+.2f} % ({largest[1][1]:+.2f} to {largest[1][2]:+.2f}, {largest[1][4]} rounds)")
for threads in (1, 16):
    worst = max((item for item in tpch.items() if item[0][1] == threads), key=lambda item: item[1][0])
    print(f"worst with {threads}: {worst[0][2]} {worst[1][0]:+.2f} % ({worst[1][1]:+.2f} to {worst[1][2]:+.2f}, "
          f"{worst[1][4]} rounds)")
for key, value in others:
    print(f"not within: {key[2]} {key[1]} {value}")

print("== rule 4: TPC-H total at most 1.005")
totals = {}
for line in open(f"{directory}/summary-tpch.txt"):
    match = re.match(r"total (\d+) threads (\S+): ([0-9.]+) over (\d+) rounds", line)
    if match:
        totals.setdefault(int(match[1]), {})[match[2]] = (float(match[3]), int(match[4]))
rule4 = True
for threads, values in sorted(totals.items()):
    median = statistics.median(values[layout][0] for layout in LAYOUTS)
    rule4 &= median <= 1.005
    print(f"{threads}: {median:.4f} (layouts {values}) {'holds' if median <= 1.005 else 'BROKEN'}")

print("== rule 5: peak memory at most 1.04 of packed10, median of 3 runs")
peak = {}
for row in csv.DictReader(open(f"{directory}/memory.csv")):
    peak.setdefault((row["query"], int(row["threads"]), row["binary"]), []).append(int(row["peak_kib"]))
ratios = []
for query, threads in sorted({(query, threads) for query, threads, _ in peak}):
    base = statistics.median(peak[query, threads, "packed10"])
    for layout in LAYOUTS:
        assert len(peak[query, threads, layout]) == 3
        ratios.append((statistics.median(peak[query, threads, layout]) / base, query, threads, layout))
rule5 = max(ratios)[0] <= 1.04 and len(ratios) == 23 * 2 * 3
print(f"{len(ratios)} ratios, largest {max(ratios)}, dense_three_columns "
      f"{sorted(round(r[0], 4) for r in ratios if r[1] == 'dense_three_columns')}")

for number, holds in enumerate((rule1, rule2, rule3, rule4, rule5), start=1):
    print(f"rule {number}: {'holds' if holds else 'BROKEN'}")
