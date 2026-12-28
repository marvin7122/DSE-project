import csv
import statistics
import sys

# E113 stage 2: evaluate_stage2.py <results/e113-stage2>. Applies the rules on the shapes and on TPC-H.
directory = sys.argv[1]


def read(path):
    """Return the median of the counted executions with the extension per query."""
    times = {}
    for row in csv.DictReader(open(path)):
        if row["repetition"] != "0" and row["unchained"] == "true":
            times.setdefault(row["query"], []).append(1000 * float(row["seconds"]))
    return {query: statistics.median(values) for query, values in times.items()}


def of_binary(threads, binary):
    """Return per shape the median over the 4 rounds."""
    rounds = [read(f"{directory}/shapes/shapes-{threads}threads-{binary}-round{r}.csv") for r in range(1, 5)]
    assert all(len(times) == 10 for times in rounds), (threads, binary)
    return {shape: statistics.median(times[shape] for times in rounds) for shape in rounds[0]}


layouts = {"old": ["packed6", "e113-old2", "e113-old3"], "new": ["e113-f3", "e113-new2", "e113-new3"]}
failed = []
for threads, limit in ((1, 0.015), (16, 0.03)):
    old, new = ([of_binary(threads, binary) for binary in layouts[source]] for source in ("old", "new"))
    base, control = of_binary(threads, "packed6"), of_binary(threads, "packed6-control")
    print(f"== {threads} threads: shape | old median of layouts | new | change | per layout | control")
    for shape in old[0]:
        old_times, new_times = [x[shape] for x in old], [x[shape] for x in new]
        change = statistics.median(new_times) / statistics.median(old_times) - 1
        control_change = control[shape] / base[shape] - 1
        allowed = max(0.0, control_change) if shape == "sparse_ten_percent_match" else limit
        if change > allowed:
            failed.append((shape, threads, round(100 * change, 2)))
        print(f"  {shape:28} {statistics.median(old_times):7.1f} {statistics.median(new_times):7.1f} {100 * change:+6.2f} % | "
              + " ".join(f"{100 * (n / o - 1):+.1f}" for o, n in zip(old_times, new_times))
              + f" | {100 * control_change:+.2f}")
print("shapes over their limit:", failed)


def total(binary, threads, round_number):
    times = read(f"{directory}/tpch/{binary}-{threads}threads-round{round_number}.csv")
    assert len(times) == 22, (binary, threads, round_number, len(times))
    return sum(times.values())


for threads, rounds in ((1, 4), (16, 16)):
    for binary in ("packed6-control", "e113-f3"):
        ratios = [total(binary, threads, r) / total("packed6", threads, r) for r in range(1, rounds + 1)]
        print(f"TPC-H, {threads} threads, {binary}/packed6 over {rounds} rounds: median {statistics.median(ratios):.4f} "
              f"min {min(ratios):.4f} max {max(ratios):.4f}")
