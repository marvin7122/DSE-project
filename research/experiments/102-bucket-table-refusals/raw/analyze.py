import collections
import csv
import glob
import re
import statistics
import sys

# analyze.py <count.txt> [<results directory>]: the refusals, and with results the ratios and the rules of E102.
BASELINE = "packed4"
VARIANTS = ["e101-fill50", "e101-chain128"]


def counts(path):
    cases = {}
    for line in open(path):
        if line.startswith("@"):
            fields = dict(part.split("=") for part in line[2:].split())
            key = (fields["rows"], fields["columns"], fields["match"], fields["threads"])
            current = cases.setdefault((key, fields["build"]), {})
        elif line.startswith("E101"):
            current[line.split()[1]] = dict(part.split("=") for part in line.split()[2:])
        else:
            sys.exit("unexpected line: " + line)
    return cases


def geometric_mean(values):
    return statistics.geometric_mean(values) if values else float("nan")


count = counts(sys.argv[1])
keys = list(dict.fromkeys(key for key, _ in count))
print("rows,columns,match,threads | width, buckets, fill, result, longest run of the baseline | fill50 | chain128")
for key in keys:
    line = [",".join(key)]
    for build in ["count", "count-fill50", "count-chain128"]:
        entry = count[key, build]
        table, built = entry["table"], entry["build"]
        # DuckDB drops the few build keys outside the range of the probe keys, so the build side can be a few rows smaller.
        assert 0 <= int(key[0]) - int(table["tuples"]) < 100 and table["dense"] == "0", (key, build, entry)
        assert built["tuples"] == table["tuples"], (key, build, entry)
        longest = int(built["miss_max"])
        line.append(f'{built["width"]}, {built["buckets"]}, {built["fill"]}, {built["result"]}, {built["hit_max"]}/{longest}')
    print(" | ".join(line))
refused = {key for key in keys if count[key, "count"]["build"]["result"] != "ok"}
for build in ["count", "count-fill50", "count-chain128"]:
    print(f'{build}: refuses {sum(count[key, build]["build"]["result"] != "ok" for key in keys)} of {len(keys)}')
if len(sys.argv) < 3:
    sys.exit()

results = sys.argv[2]
values = collections.defaultdict(list)
for row in csv.DictReader(open(f"{results}/times.csv")):
    if row["repetition"] != "0":
        values[(row["rows"], row["columns"], row["match"], row["threads"]), row["binary"]].append(float(row["seconds"]))
assert all(len(values[key, v]) == 30 for key in keys for v in [BASELINE, "e101-control"] + VARIANTS)
time = {k: statistics.median(v) for k, v in values.items()}
ratio = {(key, v): time[key, v] / time[key, BASELINE] for key in keys for v in ["e101-control"] + VARIANTS}
memory = collections.defaultdict(list)
for row in csv.DictReader(open(f"{results}/memory.csv")):
    memory[(row["rows"], row["columns"], row["match"]), row["binary"]].append(int(row["max_rss_kib"]) / 1024)
rss = {k: statistics.median(v) for k, v in memory.items()}

print("\ncase | baseline refuses | packed4 ms | control % | fill50 % | chain128 % | packed4 MiB | fill50 % | chain128 %")
for key in keys:
    line = [",".join(key), "yes" if key in refused else "no", f"{time[key, BASELINE] * 1000:.0f}"]
    line += [f"{(ratio[key, v] - 1) * 100:+.1f}" for v in ["e101-control"] + VARIANTS]
    if key[3] == "16":
        base = rss[key[:3], BASELINE]
        line += [f"{base:.0f}"] + [f"{(rss[key[:3], v] / base - 1) * 100:+.1f}" for v in VARIANTS]
    print(" | ".join(line))

print()
for v in ["e101-control"] + VARIANTS:
    for group, members, limits in [
        ("refused", [k for k in keys if k in refused], {"1": (0.95, 0.03), "16": (0.95, 0.03)}),
        ("not refused", [k for k in keys if k not in refused], {"1": (1.01, 0.03), "16": (1.01, 0.05)}),
    ]:
        for threads, (mean_limit, case_limit) in limits.items():
            chosen = [k for k in members if k[3] == threads]
            mean = geometric_mean([ratio[k, v] for k in chosen])
            worst = max(chosen, key=lambda k: ratio[k, v])
            over = [
                ",".join(k)
                for k in chosen
                if ratio[k, v] - 1 > max(case_limit, abs(ratio[k, "e101-control"] - 1))
            ]
            print(
                f"{v} {group} {threads} threads ({len(chosen)} cases): geometric mean {mean:.4f} (limit {mean_limit}),"
                f" best {min(ratio[k, v] for k in chosen):.3f}, worst {ratio[worst, v]:.3f} ({','.join(worst)}),"
                f" over the case limit: {over}"
            )
    print(f"{v}: geometric mean of all {len(keys)} cases {geometric_mean([ratio[k, v] for k in keys]):.4f}")
for v in ["e101-control"] + VARIANTS:
    cases = dict.fromkeys(k[:3] for k in keys)
    worst = max(cases, key=lambda c: rss[c, v] / rss[c, BASELINE])
    print(
        f"{v}: peak memory at most {(rss[worst, v] / rss[worst, BASELINE] - 1) * 100:+.1f} % ({','.join(worst)}),"
        f" geometric mean {geometric_mean([rss[c, v] / rss[c, BASELINE] for c in cases]):.4f}"
    )

for threads in ["1", "16"]:
    shapes = collections.defaultdict(list)
    for path in glob.glob(f"{results}/shapes/shapes-{threads}threads-*.csv"):
        binary = re.match(r".*threads-(.+)-round\d+\.csv", path)[1]
        for row in csv.DictReader(open(path)):
            if row["unchained"] == "true" and row["repetition"] != "0":
                shapes[row["query"], binary].append(float(row["seconds"]))
    print(f"\nshapes, {threads} threads: packed4 ms, control %, chain128 %")
    for query in dict.fromkeys(q for q, _ in shapes):
        base = statistics.median(shapes[query, BASELINE])
        changes = [(statistics.median(shapes[query, v]) / base - 1) * 100 for v in ["e101-control", "e101-chain128"]]
        print(f"{query}: {base * 1000:.1f}, {changes[0]:+.1f}, {changes[1]:+.1f}")
