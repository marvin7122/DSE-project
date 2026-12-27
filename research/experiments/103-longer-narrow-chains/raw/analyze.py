import collections
import csv
import statistics
import sys

# analyze.py <count.txt> [<results directory>]: the refusals, and with results the ratios and rules (b) to (d) of E103.
BASELINE, CONTROL, VARIANT = "packed4", "e103-control", "e103-narrow128"
BUILDS = ["e102-count", "e103-count-narrow128"]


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


count = counts(sys.argv[1])
keys = list(dict.fromkeys(key for key, _ in count))
print("rows,columns,match,threads | width, buckets, fill, result, longest hit/miss: baseline | narrow128")
for key in keys:
    line = [",".join(key)]
    for build in BUILDS:
        table, built = count[key, build]["table"], count[key, build]["build"]
        # DuckDB drops the few build keys outside the range of the probe keys, so the build side can be a few rows smaller.
        assert 0 <= int(key[0]) - int(table["tuples"]) < 100 and table["dense"] == "0", (key, build, table)
        assert (table["width"] == "32") == (key[1] == "wide"), (key, table)
        line.append(f'{built["width"]}, {built["buckets"]}, {built["fill"]}, {built["result"]}, {built["hit_max"]}/{built["miss_max"]}')
    print(" | ".join(line))
refused = {key for key in keys if count[key, BUILDS[0]]["build"]["result"] != "ok"}
for build in BUILDS:
    refusals = [",".join(k) for k in keys if count[k, build]["build"]["result"] != "ok"]
    print(f"{build}: refuses {len(refusals)} of {len(keys)}: {refusals}")
if len(sys.argv) < 3:
    sys.exit()

results = sys.argv[2]
values = collections.defaultdict(list)
for row in csv.DictReader(open(f"{results}/times.csv")):
    if row["repetition"] != "0":
        values[(row["rows"], row["columns"], row["match"], row["threads"]), row["binary"]].append(float(row["seconds"]))
assert all(len(values[key, v]) == 30 for key in keys for v in [BASELINE, CONTROL, VARIANT])
time = {k: statistics.median(v) for k, v in values.items()}
ratio = {(key, v): time[key, v] / time[key, BASELINE] for key in keys for v in [CONTROL, VARIANT]}
memory = collections.defaultdict(list)
for row in csv.DictReader(open(f"{results}/memory.csv")):
    memory[(row["rows"], row["columns"], row["match"], row["threads"]), row["binary"]].append(int(row["max_rss_kib"]) / 1024)
rss = {k: statistics.median(v) for k, v in memory.items()}

print("\ncase | baseline refuses | packed4 ms | control % | narrow128 % | packed4 MiB | control % | narrow128 %")
for key in keys:
    base = rss[key, BASELINE]
    line = [",".join(key), "yes" if key in refused else "no", f"{time[key, BASELINE] * 1000:.1f}"]
    line += [f"{(ratio[key, v] - 1) * 100:+.1f}" for v in [CONTROL, VARIANT]]
    line += [f"{base:.0f}"] + [f"{(rss[key, v] / base - 1) * 100:+.1f}" for v in [CONTROL, VARIANT]]
    print(" | ".join(line))

print()
for v in [CONTROL, VARIANT]:
    groups = [
        ("(b) refused", [k for k in keys if k in refused], {"1": (0.95, 0.03), "16": (0.95, 0.03)}),
        ("(c) not refused and wide", [k for k in keys if k not in refused or k[1] == "wide"], {"1": (1.01, 0.03), "16": (1.01, 0.05)}),
    ]
    for group, members, limits in groups:
        if group == "(b) refused":
            members = [k for k in members if k[1] != "wide"]
        for threads, (mean_limit, case_limit) in limits.items():
            chosen = [k for k in members if k[3] == threads]
            mean = statistics.geometric_mean([ratio[k, v] for k in chosen])
            worst = max(chosen, key=lambda k: ratio[k, v])
            over = [
                f"{','.join(k)} {(ratio[k, v] - 1) * 100:+.1f} (control {(ratio[k, CONTROL] - 1) * 100:+.1f})"
                for k in chosen
                if ratio[k, v] - 1 > max(case_limit, abs(ratio[k, CONTROL] - 1))
            ]
            print(
                f"{v} {group} {threads} threads ({len(chosen)} cases): geometric mean {mean:.4f} (limit {mean_limit}),"
                f" best {min(ratio[k, v] for k in chosen):.3f}, worst {ratio[worst, v]:.3f} ({','.join(worst)}), over: {over}"
            )
    worst = max(keys, key=lambda k: rss[k, v] / rss[k, BASELINE])
    print(f"{v} (d) peak memory at most {(rss[worst, v] / rss[worst, BASELINE] - 1) * 100:+.1f} % ({','.join(worst)}), limit +3 %")
