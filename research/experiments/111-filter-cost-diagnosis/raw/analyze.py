import csv
import statistics
import sys

# E111: analyze.py <results/e111>. Per case the median over the rounds of the median of the 5 counted executions, in ms.
directory = sys.argv[1]
executions = {}
for row in csv.DictReader(open(directory + "/times.csv")):
    if row["repetition"] != "0":
        key = (row["case"], row["binary"], row["phase"])
        executions.setdefault(key, {}).setdefault(row["round"], []).append(1000 * float(row["seconds"]))
ms = {key: statistics.median(statistics.median(v) for v in rounds.values()) for key, rounds in executions.items()}

cases = ["sparse_one_column", "sparse_one_null", "sparse_text", "dense_duplicates", "dense_skewed",
         "sparse_three_columns", "synthetic_8m"]
base = ["packed4", "e111-base-l2", "e111-base-l3"]
adaptive = ["e108-adaptive", "e111-c-l2", "e111-c-l3"]
print("Total time in ms. Layouts 1, 2, 3.")
print("case | base | C | control | built | neither")
for case in cases:
    total = lambda binary: ms[case, binary, "total"]
    print(case, "|", " ".join(f"{total(b):.1f}" for b in base), "|", " ".join(f"{total(b):.1f}" for b in adaptive), "|",
          f"{total('e108-control'):.1f} | {total('e111-built'):.1f} | {total('e111-neither'):.1f}")

print("\nSplit of C minus baseline in ms.")
print("case | C-base in layout 1 | median over 3 layouts of each | layout part (difference of the two) | "
      "filter writes (built-neither) | code without filter writes (neither-base) | choice (C-built) | control-base")
for case in cases:
    total = lambda binary: ms[case, binary, "total"]
    first = total("e108-adaptive") - total("packed4")
    median = statistics.median(map(total, adaptive)) - statistics.median(map(total, base))
    print(case, f"| {first:+.1f} | {median:+.1f} | {first - median:+.1f} | {total('e111-built') - total('e111-neither'):+.1f} "
          f"| {total('e111-neither') - total('packed4'):+.1f} | {total('e108-adaptive') - total('e111-built'):+.1f} "
          f"| {total('e108-control') - total('packed4'):+.1f}")

print("\nTimer builds in ms: build_table and probe_chunk (layout 1 of each source).")
print("case | build: base C built neither | probe: base C built neither | total: base C built neither")
for case in cases:
    line = [case]
    for phase in ("build", "probe", "total"):
        line.append(" ".join(f"{ms[case, 'e111-t-' + v, phase]:.1f}" for v in ("base", "c", "built", "neither")))
    print(" | ".join(line))

print("\nWhole process, user space, median of 3 processes with one execution each.")
misses = {}
for row in csv.DictReader(open(directory + "/misses.csv")):
    misses.setdefault((row["case"], row["event"], row["binary"]), []).append(float(row["value"]))
print("case | event | packed4 | e108-adaptive | e111-built | e111-neither")
for case in cases:
    for event in ("task-clock:u", "instructions:u", "cache-misses:u", "dTLB-load-misses:u", "page-faults:u"):
        print(case, "|", event, "|", " | ".join(
            f"{statistics.median(misses[case, event, b]):,.0f}"
            for b in ("packed4", "e108-adaptive", "e111-built", "e111-neither")))
