"""E115: evaluate.py <results/e115>. Applies the rules 1 to 3 of the README to the raw times."""
import csv
import glob
import re
import statistics
import sys

directory = sys.argv[1]
median = statistics.median


def read(path):
    """Return per query the median of the counted executions with the extension, in ms."""
    times = {}
    for row in csv.DictReader(open(path)):
        if row["repetition"] != "0" and row["unchained"] == "true":
            times.setdefault(row["query"], []).append(1000 * float(row["seconds"]))
    return {query: median(values) for query, values in times.items()}


def of_binary(threads, binary):
    """Return per shape the median over the 4 rounds."""
    rounds = [read(f"{directory}/shapes/shapes-{threads}threads-{binary}-round{n}.csv") for n in range(1, 5)]
    assert all(len(times) == 10 for times in rounds), (threads, binary)
    return {shape: median(times[shape] for times in rounds) for shape in rounds[0]}


layouts = {"old": ["packed6", "e115-old2", "e115-old3"], "new": ["e115-final", "e115-new2", "e115-new3"]}
failures = []
for threads, limit in ((1, 0.015), (16, 0.03)):
    old, new = ([of_binary(threads, binary) for binary in layouts[source]] for source in ("old", "new"))
    base, control = of_binary(threads, "packed6"), of_binary(threads, "packed6-control")
    print(f"== {threads} threads: shape | old median of layouts | new | change | per layout | control")
    for shape in old[0]:
        old_times, new_times = [x[shape] for x in old], [x[shape] for x in new]
        change = median(new_times) / median(old_times) - 1
        control_change = control[shape] / base[shape] - 1
        print(f"  {shape:28} {median(old_times):7.1f} {median(new_times):7.1f} {100 * change:+6.2f} % | "
              + " ".join(f"{100 * (n / o - 1):+.1f}" for o, n in zip(old_times, new_times))
              + f" | {100 * control_change:+.2f}")
        if shape != "sparse_duplicates":
            if change > limit:
                failures.append(("rule 2", shape, threads, round(100 * change, 2)))
        elif threads == 1:
            ratios = [n / base[shape] - 1 for n in new_times]
            print("    new layouts against packed6:", " ".join(f"{100 * x:+.2f}" for x in ratios))
            if change > -0.04 or any(ratio >= control_change for ratio in ratios):
                failures.append(("rule 1", shape, threads, round(100 * change, 2)))
        elif change > control_change:
            failures.append(("rule 1", shape, threads, round(100 * change, 2), round(100 * control_change, 2)))

for threads, limit in ((1, 0.02), (16, 0.03)):
    count = len(glob.glob(f"{directory}/tpch/packed6-{threads}threads-round*.csv"))
    times = {binary: [read(f"{directory}/tpch/{binary}-{threads}threads-round{n}.csv") for n in range(1, count + 1)]
             for binary in ("packed6", "packed6-control", "e115-final")}
    assert all(len(one_round) == 22 for rounds in times.values() for one_round in rounds), threads
    for binary in ("packed6-control", "e115-final"):
        ratios = [sum(new.values()) / sum(old.values()) for new, old in zip(times[binary], times["packed6"])]
        print(f"TPC-H, {threads} threads, {binary}/packed6 over {count} rounds: median {median(ratios):.4f} "
              f"min {min(ratios):.4f} max {max(ratios):.4f}")
        if binary == "e115-final" and median(ratios) > 1.005:
            failures.append(("rule 3", "total", threads, round(median(ratios), 4)))
    print(f"  query | new/packed6 | control/packed6 | difference | control spread (limit {100 * limit:.0f} %)")
    for query in sorted(times["packed6"][0], key=lambda name: int(re.sub(r"\D", "", name))):
        new, control = ([x[query] / y[query] for x, y in zip(times[binary], times["packed6"])]
                        for binary in ("e115-final", "packed6-control"))
        quartiles = statistics.quantiles(control, n=4)
        difference, spread = median(new) - median(control), quartiles[2] - quartiles[0]
        over = difference > limit
        if over:
            failures.append(("rule 3", query, threads, round(100 * difference, 2), "spread", round(100 * spread, 2)))
        print(f"  {query:7} {median(new):.4f} {median(control):.4f} {100 * difference:+6.2f} % {100 * spread:5.2f} %"
              + ("  OVER" if over else ""))
print("over the limit:", failures)
