import collections
import csv
import glob
import re
import statistics
import sys

# analyze.py tpch <directory> <threads> <rounds> | shapes <directory> | memory <csv> | clue <csv>
VARIANTS = ["packed4", "e101-control", "e101-fill25", "e101-fill50", "e101-chain128"]


def medians(path):
    values = collections.defaultdict(list)
    for row in csv.DictReader(open(path)):
        if row["unchained"] == "true" and row["repetition"] != "0":
            values[row["query"]].append(float(row["seconds"]))
    return {query: statistics.median(seconds) for query, seconds in values.items()}


def tpch(directory, threads, rounds):
    totals = collections.defaultdict(dict)
    for path in glob.glob(f"{directory}/both-{threads}threads-*.csv"):
        match = re.match(rf".*both-{threads}threads-(.+)-round(\d+)\.csv", path)
        times = medians(path)
        assert len(times) == 22, path
        totals[match[1]][int(match[2])] = sum(times.values())
    for variant in VARIANTS[1:]:
        if variant not in totals:
            continue
        ratios = [totals[variant][r] / totals["packed4"][r] for r in range(1, rounds + 1)]
        median = statistics.median(ratios)
        print(f"{variant}: {median:.4f} ({min(ratios):.3f} to {max(ratios):.3f})")
        if variant == "e101-control":
            print(f"control {'valid' if 0.99 <= median <= 1.01 else 'INVALID'}")


def shapes(directory):
    for threads in (1, 16):
        values = collections.defaultdict(list)
        rounds = collections.Counter()
        for path in glob.glob(f"{directory}/shapes-{threads}threads-*.csv"):
            variant = re.match(rf".*threads-(.+)-round\d+\.csv", path)[1]
            rounds[variant] += 1
            for row in csv.DictReader(open(path)):
                if row["unchained"] == "true" and row["repetition"] != "0":
                    values[row["query"], variant].append(float(row["seconds"]))
        print(f"{threads} threads, rounds {dict(rounds)}")
        for query in dict.fromkeys(query for query, _ in values):
            base = statistics.median(values[query, "packed4"]) * 1000
            changes = [
                f"{v} {(statistics.median(values[query, v]) * 1000 / base - 1) * 100:+.1f}" for v in VARIANTS[1:4]
            ]
            print(f"{query}: {base:.1f} ms; " + "; ".join(changes))


def memory(path):
    values = collections.defaultdict(list)
    for row in csv.DictReader(open(path)):
        values[row["query"], row["binary"]].append(int(row["max_rss_kib"]) / 1024)
    for (query, binary), mib in values.items():
        base = statistics.median(values[query, "packed4"])
        value = statistics.median(mib)
        print(f"{query} {binary}: {value:.0f} MiB {(value / base - 1) * 100:+.1f} %")


def clue(path):
    values = collections.defaultdict(list)
    for row in csv.DictReader(open(path)):
        if row["repetition"] != "0":
            values[row["rows"], row["columns"], row["threads"], row["binary"]].append(float(row["seconds"]) * 1000)
    for case in dict.fromkeys(key[:3] for key in values):
        line = [f"{v} {statistics.median(values[case + (v,)]):.1f}" for v in VARIANTS]
        print(",".join(case) + ": " + "; ".join(line))


command = sys.argv[1]
if command == "tpch":
    tpch(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]))
else:
    {"shapes": shapes, "memory": memory, "clue": clue}[command](sys.argv[2])
