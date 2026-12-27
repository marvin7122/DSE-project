import csv
import re
import statistics
import sys

# E107: analyze.py <times.csv> <count.txt>. Prints the ratios of the cases and applies the rule of the README.
times = {}
for row in csv.DictReader(open(sys.argv[1])):
    if row["repetition"] != "0":
        case = (row["kind"], int(row["rows"]), row["columns"], row["match"], int(row["threads"]))
        times.setdefault(case, {}).setdefault(row["binary"], []).append(float(row["seconds"]))

faster = 0
print("kind rows columns match threads packed4_ms control unchained faster_by_the_rule")
for case in sorted(times, key=lambda c: (c[0], c[2], c[3], c[4], c[1])):
    binaries = times[case]
    assert all(len(values) == 20 for values in binaries.values()), (case, {k: len(v) for k, v in binaries.items()})
    median = {name: statistics.median(values) for name, values in binaries.items()}
    control = median["e107-control"] / median["packed4"]
    unchained = median["e107-unchained"] / median["packed4"]
    passes = unchained <= 0.95 - abs(control - 1)
    faster += passes
    print(*case, f"{median['packed4'] * 1000:.1f} {control:.3f} {unchained:.3f} {'yes' if passes else 'no'}")
print(f"rule 1: {faster} of {len(times)} cases, {'met' if 3 * faster >= len(times) else 'not met'}")

name = ""
met = []
for line in open(sys.argv[2]):
    if line.startswith("@"):
        name = line[2:].strip()
    fields = dict(re.findall(r"(\w+)=([\d.]+)", line)) if line.startswith("E107 bucket") else None
    if fields and name.startswith("tpch") and int(fields["probes"]) > 1_000_000:
        probes, hits = int(fields["probes"]), int(fields["hits"])
        misses = probes - hits
        share = misses / probes
        read = int(fields["miss_buckets"]) / misses if misses else 0.0
        print(f"{name}: tuples={fields['tuples']} probes={probes} misses={share:.3f} buckets_per_miss={read:.3f}")
        if share > 0.2 and read > 1.3:
            met.append(name)
print(f"rule 2: {'met by ' + ', '.join(met) if met else 'not met'}")
