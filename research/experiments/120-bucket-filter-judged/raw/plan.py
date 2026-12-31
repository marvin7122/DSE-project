"""Write the limits and the pilot plan of E120.

Usage: plan.py <E119's times.csv> <E117's plan-shapes.csv> <E117's plan-gate.csv> <output directory>

Of E119's times only those of the baseline are read; they set how often a start runs its query. Group a holds the cases
with 0 to 50 % matching, sparse_ten_percent_match, Q9 and Q20, with a limit of 3 %; group b all others, with 5 %.
"""
import csv
import statistics
import sys

times_path, shapes_path, tpch_path, output = sys.argv[1:]
PILOT_ROUNDS = 20
START_SECONDS = 0.06  # An assumption for the estimate of the duration only.

seconds = {}
for row in csv.DictReader(open(times_path)):
    if row["binary"] == "e116-f1" and row["repetition"] != "0":
        name = "-".join(row[column] for column in ("columns", "buckets", "rows", "match"))
        seconds.setdefault((int(row["threads"]), name), []).append(float(row["seconds"]))

plan = {}
duration = 0.0
for key, values in seconds.items():
    median = statistics.median(values)
    executions = 9 if median < 0.05 else 5 if median < 0.2 else 3
    plan[key] = executions
    duration += PILOT_ROUNDS * 2 * (START_SECONDS + (executions + 1) * median)
for path, wanted in ((shapes_path, None), (tpch_path, ("tpch9", "tpch20"))):
    for row in csv.DictReader(open(path)):
        if wanted is None or row["query"] in wanted:
            plan[(int(row["threads"]), row["query"])] = int(row["executions"])

with open(output + "/plan-pilot.csv", "w") as pilot, open(output + "/limits.csv", "w") as limits:
    pilot.write("threads,query,rounds,executions,measure\n")
    limits.write("threads,query,limit,judged by\n")
    for (threads, name), executions in sorted(plan.items()):
        is_case = name.startswith(("narrow-", "wide-"))
        in_a = name in ("sparse_ten_percent_match", "tpch9", "tpch20") or (is_case and not name.endswith("-100"))
        pilot.write(f"{threads},{name},{PILOT_ROUNDS},{executions},time-only\n")
        limits.write(f"{threads},{name},{0.03 if in_a else 0.05},time-only\n")
print(f"{len(plan)} queries (expected 88); the cases of the pilot take about {duration / 60:.0f} minutes, "
      "the shapes and TPC-H come on top")
