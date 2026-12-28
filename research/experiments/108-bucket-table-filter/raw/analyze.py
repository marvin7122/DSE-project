import csv
import glob
import math
import statistics
import sys

# E108 stage 1: analyze.py <results/e108>. Prints the ratios to the baseline and applies rules (a) to (c) of the README.
directory = sys.argv[1]
BASELINE, CONTROL = "packed4", "e108-control"
VARIANTS = sys.argv[2].split() if len(sys.argv) > 2 else ["e108-overflow", "e108-filter"]
REFERENCES = ["e108-unchained"] if len(sys.argv) <= 2 else []
times = {}  # times[group, case][binary] = the counted executions, or the round medians.
for row in csv.DictReader(open(directory + "/times.csv")):
    if row["repetition"] == "0":
        continue
    case = (row["columns"], int(row["buckets"]), int(row["rows"]), int(row["match"]), int(row["threads"]))
    group = "a" if int(row["match"]) <= 50 else "b"
    times.setdefault((group, case), {}).setdefault(row["binary"], []).append(float(row["seconds"]))
for kind in ("shapes", "tpch"):
    for path in glob.glob(f"{directory}/{kind}/*.csv"):
        name = path.rsplit("/", 1)[1][:-4]
        _, threads, rest = name.split("-", 2)
        binary = rest.rsplit("-", 1)[0]
        of_query = {}
        for row in csv.DictReader(open(path)):
            if row["repetition"] != "0" and row["unchained"] == "true":
                of_query.setdefault(row["query"], []).append(float(row["seconds"]))
        for query, values in of_query.items():
            # The join of these rows has few matches; every other shape matches all probe rows or uses no bucket table.
            group = "a" if query in ("sparse_ten_percent_match", "tpch9", "tpch20") else "b"
            case = (query, int(threads.removesuffix("threads")))
            times.setdefault((group, case), {}).setdefault(binary, []).append(statistics.median(values))

ratios = {}
for key, of_binary in times.items():
    median = {binary: statistics.median(values) for binary, values in of_binary.items()}
    ratios[key] = {binary: median[binary] / median[BASELINE] for binary in median}
    ratios[key]["ms"] = 1000 * median[BASELINE]

memory = {}
for row in csv.DictReader(open(directory + "/memory.csv")):
    case = (row["columns"], int(row["buckets"]), int(row["rows"]), int(row["match"]), int(row["threads"]))
    memory.setdefault(case, {}).setdefault(row["binary"], []).append(int(row["max_rss_kib"]))


def mean(values):
    return math.exp(sum(math.log(value) for value in values) / len(values))


print("group case baseline_ms", CONTROL, *VARIANTS, *REFERENCES)
for key in sorted(ratios, key=str):
    group, case = key
    values = ratios[key]
    print(group, *case, f"{values['ms']:.1f}", *(f"{values[b]:.3f}" for b in (CONTROL, *VARIANTS, *REFERENCES)))

overall = {}
for variant in (CONTROL, *VARIANTS, *REFERENCES):
    print(f"== {variant}")
    for group, mean_limit, case_limit in (("a", 0.90, 0.03), ("b", 1.02, 0.05)):
        for threads in (1, 16):
            keys = [key for key in ratios if key[0] == group and key[1][-1] == threads]
            over = [key[1] for key in keys
                    if ratios[key][variant] > 1 + max(case_limit, abs(ratios[key][CONTROL] - 1))]
            value = mean([ratios[key][variant] for key in keys])
            print(f"  ({group}) threads={threads}: {len(keys)} cases, geometric mean {value:.3f} (limit {mean_limit}), "
                  f"min {min(ratios[k][variant] for k in keys):.3f}, max {max(ratios[k][variant] for k in keys):.3f}, "
                  f"{len(over)} over the case limit: {over}")
    worst = max((statistics.median(of[variant]) / statistics.median(of[BASELINE]), case)
                for case, of in memory.items())
    print(f"  (c) largest peak memory ratio {worst[0]:.3f} in {worst[1]}")
    overall[variant] = mean([ratios[key][variant] for key in ratios])
    print(f"  geometric mean over all cases of (a) and (b): {overall[variant]:.3f}")
