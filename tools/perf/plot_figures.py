#!/usr/bin/env python3
"""Plot a performance report of `tools/perf/run_perf_report.sh` and write its `summary.md`.

usage: python3 tools/perf/plot_figures.py <report-dir> [--out <figure-dir>] [--baseline <report-dir>]

Reads, as far as present: `kpis_run*.csv` (kpi_bench), `figure3_run*.csv`, `figure5_run*.csv`, `figure7_measured.csv`,
`figure7_model.csv`, `figure12_<tuples>_run*.csv` (also `figure12_new_<tuples>_run*.csv` of experiment 024),
`environment.txt`, `perf_stat.txt`, `perf_report.txt`. Several runs of the same point are reduced to their median.
Writes one PNG and one PDF per figure (default `<report-dir>/figures/`; the PDFs are for the LaTeX report) and
`<report-dir>/summary.md`, which the `perf` workflow shows on the run page. With `--baseline`, the KPI table gets the
change against another report, for example the artifact of an earlier run.

Needs matplotlib (`pip install matplotlib` or the distribution package `python3-matplotlib`).
"""

import argparse
import csv
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

import matplotlib
import matplotlib.ticker

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402  (the backend has to be chosen first)

# The paper's tables first, then the additions, with one fixed color each, so that every figure reads the same way.
TABLE_STYLE = {
    "unchained": ("unchained", "tab:blue", "-"),
    "unchained_without_filter": ("unchained, no filter", "tab:blue", "--"),
    "chained": ("chained", "tab:orange", "-"),
    "chained_without_filter": ("chained, no filter", "tab:orange", "--"),
    "robin_hood": ("Robin Hood (addition)", "tab:green", ":"),
}

KPI_ORDER = [
    "probe_miss_ns", "probe_half_ns", "probe_hit_m1_ns", "probe_hit_m8_ns",
    "build_fresh_ns_per_tuple", "build_reused_ns_per_tuple",
    "build_parallel8_ns_per_tuple", "build_parallel16_ns_per_tuple",
    "build_parallel1_large_ns_per_tuple", "build_parallel2_large_ns_per_tuple", "build_parallel8_large_ns_per_tuple",
]
# The worker count of each parallel KPI, to flag the ones that need more CPUs than the machine has.
KPI_THREADS = {"build_parallel8_ns_per_tuple": 8, "build_parallel16_ns_per_tuple": 16,
               "build_parallel2_large_ns_per_tuple": 2, "build_parallel8_large_ns_per_tuple": 8}


def read_rows(paths):
    rows = []
    for path in paths:
        with path.open(newline="") as file:
            rows.extend(csv.DictReader(file))
    return rows


def read_kpis(report_dir):
    """Return the median of every KPI over all runs, and the run count."""
    values = defaultdict(list)
    paths = sorted(report_dir.glob("kpis_run*.csv"))
    for path in paths:
        for line in path.read_text().splitlines():
            metric, _, value = line.partition(",")
            if value:
                values[metric].append(float(value))
    return {metric: statistics.median(runs) for metric, runs in values.items()}, len(paths)


def read_environment(report_dir):
    path = report_dir / "environment.txt"
    if not path.exists():
        return {}
    pairs = (line.split(": ", 1) for line in path.read_text().splitlines() if ": " in line)
    return {key: value for key, value in pairs}


def median_by(rows, key_columns, value_column):
    """Group `rows` by `key_columns` and return the median of `value_column` per group."""
    groups = defaultdict(list)
    for row in rows:
        if row.get(value_column) not in (None, ""):
            groups[tuple(row[column] for column in key_columns)].append(float(row[value_column]))
    return {key: statistics.median(values) for key, values in groups.items()}


def save(figure, figure_dir, name, written):
    for suffix in ("png", "pdf"):
        figure.savefig(figure_dir / f"{name}.{suffix}", dpi=150, bbox_inches="tight")
    plt.close(figure)
    written.append(f"{name}.png")


def plot_by_table(medians, x_label, y_label, title, x_log2=False):
    """Line per table from `{(x, table): y}`."""
    figure, axes = plt.subplots(figsize=(6, 4))
    tables = sorted({table for _, table in medians}, key=lambda table: list(TABLE_STYLE).index(table)
                    if table in TABLE_STYLE else len(TABLE_STYLE))
    for table in tables:
        points = sorted((float(x), y) for (x, row_table), y in medians.items() if row_table == table)
        label, color, line_style = TABLE_STYLE.get(table, (table, None, "-"))
        axes.plot([x for x, _ in points], [y for _, y in points], marker="o", markersize=3, label=label, color=color,
                  linestyle=line_style)
    if x_log2:
        axes.set_xscale("log", base=2)
        x_max = max(float(x) for x, _ in medians)
        axes.set_xticks([2**exponent for exponent in range(int(x_max).bit_length()) if 2**exponent <= x_max])
        axes.xaxis.set_major_formatter(matplotlib.ticker.ScalarFormatter())
    axes.set_xlabel(x_label)
    axes.set_ylabel(y_label)
    axes.set_title(title)
    axes.set_ylim(bottom=0)
    axes.grid(alpha=0.3)
    axes.legend()
    return figure


def plot_figure3(report_dir, figure_dir, written):
    rows = read_rows(sorted(report_dir.glob("figure3_run*.csv")))
    if rows:
        medians = median_by(rows, ("multiplicity", "table"), "ns_per_probe")
        save(plot_by_table(medians, "build tuples per key (multiplicity)", "ns per probe",
                           "Figure 3: probe time by multiplicity", x_log2=True), figure_dir, "figure3", written)


def plot_figure5(report_dir, figure_dir, written):
    rows = read_rows(sorted(report_dir.glob("figure5_run*.csv")))
    if rows:
        medians = median_by(rows, ("hit_fraction", "table"), "ns_per_probe")
        save(plot_by_table(medians, "share of probes with a partner", "ns per probe",
                           "Figure 5: probe time by selectivity"), figure_dir, "figure5", written)


def plot_figure7(report_dir, figure_dir, written):
    measured = read_rows([report_dir / "figure7_measured.csv"]) if (report_dir / "figure7_measured.csv").exists() else []
    model = read_rows([report_dir / "figure7_model.csv"]) if (report_dir / "figure7_model.csv").exists() else []
    if not measured and not model:
        return
    figure, (left, right) = plt.subplots(1, 2, figsize=(11, 4))
    if model:
        for load_factor in sorted({row["load_factor"] for row in model}):
            points = sorted((int(row["tag_bits"]), float(row["false_positive_rate"]))
                            for row in model if row["load_factor"] == load_factor)
            label = "averaged over sizes" if load_factor == "size_averaged" else f"load factor {float(load_factor):.2f}"
            left.plot([x for x, _ in points], [y for _, y in points], marker="o", markersize=3, label=label)
        left.set_xlabel("tag bits per tuple (16-bit filter)")
        left.set_ylabel("false-positive rate (model)")
        left.set_yscale("log")
        left.set_title("Figure 7: filter false positives, model")
        left.grid(alpha=0.3, which="both")
        left.legend()
    if measured:
        points = sorted((float(row["load_factor"]), float(row["measured_false_positive_rate"]),
                         float(row["model_false_positive_rate"])) for row in measured)
        right.plot([p[0] for p in points], [p[1] for p in points], marker="o", markersize=3, label="measured")
        right.plot([p[0] for p in points], [p[2] for p in points], linestyle="--", label="model")
        right.set_xlabel("load factor")
        right.set_ylabel("false-positive rate (4 tag bits)")
        right.set_title("measured against the model")
        right.set_ylim(bottom=0)
        right.grid(alpha=0.3)
        right.legend()
    save(figure, figure_dir, "figure7", written)


def plot_figure12(report_dir, figure_dir, written):
    paths_by_size = defaultdict(list)
    for path in report_dir.glob("figure12_*run*.csv"):
        match = re.fullmatch(r"figure12_(?:new_)?(\d+)_run\d+\.csv", path.name)
        if match:
            paths_by_size[int(match.group(1))].append(path)
    for tuples, paths in sorted(paths_by_size.items()):
        medians = median_by(read_rows(sorted(paths)), ("threads", "table", "partitions"), "gigabytes_per_second")
        # The unchained build is measured for several partition counts; the figure shows the best one per thread count,
        # as a system would choose it.
        best = defaultdict(float)
        for (threads, table, _), gigabytes_per_second in medians.items():
            best[(threads, table)] = max(best[(threads, table)], gigabytes_per_second)
        figure = plot_by_table(best, "threads", "GB/s (best partition count)",
                               f"Figure 12: build throughput, {format(tuples, ',').replace(',', chr(39))} tuples",
                               x_log2=True)
        save(figure, figure_dir, f"figure12_{tuples}", written)


def shorten_symbol(symbol):
    """Shorten a C++ symbol of `perf report` for the summary: template arguments and parameter lists become `…`."""
    shortened, depth = [], 0
    for character in symbol:
        if character in "<(":
            if depth == 0:
                shortened.append(character + "…")
            depth += 1
        elif character in ">)" and depth > 0:
            depth -= 1
            if depth == 0:
                shortened.append(character)
        elif depth == 0:
            shortened.append(character)
    return "".join(shortened)


def kpi_table(kpis, baseline, cpu_count):
    lines = ["| KPI | median | " + ("baseline | change |" if baseline else ""),
             "|---|---:|" + ("---:|---:|" if baseline else "")]
    for metric in [m for m in KPI_ORDER if m in kpis] + sorted(set(kpis) - set(KPI_ORDER)):
        note = " (threads share CPUs)" if cpu_count and KPI_THREADS.get(metric, 1) > cpu_count else ""
        row = f"| `{metric}`{note} | {kpis[metric]:.3f} |"
        if baseline:
            if metric in baseline and baseline[metric] > 0:
                row += f" {baseline[metric]:.3f} | {100 * (kpis[metric] / baseline[metric] - 1):+.1f} % |"
            else:
                row += " | |"
        lines.append(row)
    return lines


def write_summary(report_dir, figure_dir, written, baseline_dir):
    environment = read_environment(report_dir)
    kpis, kpi_runs = read_kpis(report_dir)
    baseline = read_kpis(baseline_dir)[0] if baseline_dir else None
    cpu_count = int(environment["cpus"]) if environment.get("cpus", "").isdigit() else 0
    lines = ["# Performance report", ""]
    if environment:
        lines += [f"Commit `{environment.get('commit', 'unknown')[:12]}`, {environment.get('mode', '')} mode, "
                  f"{environment.get('date', '')}. CPU: {environment.get('cpu', 'unknown')}, {cpu_count} CPUs, "
                  f"L3 {environment.get('l3', 'unknown')}. Load before/after: {environment.get('load_before', '?')} / "
                  f"{environment.get('load_after', '?')}.", ""]
    if 0 < cpu_count < 16:
        lines += ["> Fewer CPUs than the parallel benchmarks use: their threads share CPUs. Numbers from a shared or "
                  "virtual machine show trends only; the evidence comes from the benchmark server "
                  "(`research/PROTOCOL.md`).", ""]
    if kpis:
        lines += [f"## KPIs (`kpi_bench`, median of {kpi_runs} run{'s' if kpi_runs != 1 else ''}, lower is better)", ""]
        lines += kpi_table(kpis, baseline, cpu_count) + [""]
    if written:
        relative = figure_dir.relative_to(report_dir) if figure_dir.is_relative_to(report_dir) else figure_dir
        lines += ["## Figures", "", "In the artifact: " + ", ".join(f"`{relative}/{name}`" for name in written)
                  + " (each also as PDF).", ""]
    perf_stat = report_dir / "perf_stat.txt"
    if perf_stat.exists():
        counters = [line.rstrip() for line in perf_stat.read_text().splitlines() if re.match(r"\s+[\d.,<]", line)]
        lines += ["## Hardware counters (`perf stat`, one `kpi_bench` run)", "", "```", *counters, "```", ""]
    perf_report = report_dir / "perf_report.txt"
    if perf_report.exists():
        hottest = []
        for line in perf_report.read_text().splitlines():
            match = re.match(r"\s+(\d+\.\d+%)\s+\[[.k]\]\s+(.*?)\s+(?:-\s+)*-?\s*$", line)
            if match and len(hottest) < 15:
                hottest.append(f"{match.group(1):>7}  {shorten_symbol(match.group(2))}")
        if hottest:
            lines += ["## Hottest functions (`perf record` of one `kpi_bench` run, self time, with the workload "
                      "generation)", "", "```", *hottest, "```", ""]
        if (report_dir / "flamegraph.svg").exists():
            lines += ["Flame graph: `flamegraph.svg` in the artifact (open it in a browser).", ""]
    if (report_dir / "perf_unavailable.txt").exists():
        lines += ["No hardware counters: " + (report_dir / "perf_unavailable.txt").read_text().strip() + ".", ""]
    summary = "\n".join(lines).replace("`", "\x60")
    (report_dir / "summary.md").write_text(summary)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("report_dir", type=Path)
    parser.add_argument("--out", type=Path, help="figure directory (default: <report-dir>/figures)")
    parser.add_argument("--baseline", type=Path, help="earlier report directory to compare the KPIs with")
    arguments = parser.parse_args()
    report_dir = arguments.report_dir
    if not report_dir.is_dir():
        sys.exit(f"not a directory: {report_dir}")
    figure_dir = arguments.out or report_dir / "figures"
    figure_dir.mkdir(parents=True, exist_ok=True)
    written = []
    plot_figure3(report_dir, figure_dir, written)
    plot_figure5(report_dir, figure_dir, written)
    plot_figure7(report_dir, figure_dir, written)
    plot_figure12(report_dir, figure_dir, written)
    print(write_summary(report_dir, figure_dir, written, arguments.baseline))


if __name__ == "__main__":
    main()
