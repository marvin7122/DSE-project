"""E116: rounds of starts of several binaries in rotating order. One row per start.

Usage: ab.py <output csv> <rounds> <executions per start> <threads> <binaries,...> <queries,...>
A start is repeated if other processes used more than OTHER_LIMIT_MS of CPU time while it ran.
"""
import csv, os, statistics, sys, tempfile, time
from common import *

OTHER_LIMIT_MS = 150
EVENTS = ['task-clock', 'context-switches', 'cycles:u', 'cycles:k', 'instructions:u', 'instructions:k']


def cpu_milliseconds():
    fields = [int(x) for x in open('/proc/stat').readline().split()[1:9]]
    return 1000 * (sum(fields) - fields[3] - fields[4]) / os.sysconf('SC_CLK_TCK')


def start(binary, query, threads, executions):
    for retries in range(20):
        with tempfile.NamedTemporaryFile(mode='r') as stat:
            counter = ('perf', 'stat', '-x', ';', '-o', stat.name, '-e', ','.join(EVENTS), '--')
            busy_before, time_before = cpu_milliseconds(), time.monotonic()
            cold, samples = timed_start(binary, query, threads, executions, settings=("SET pin_threads = 'on';",),
                                        prefix=counter)
            wall = 1000 * (time.monotonic() - time_before)
            busy = cpu_milliseconds() - busy_before
            counts = {f[2]: float(f[0]) for f in (line.split(';') for line in stat) if len(f) > 3 and f[2]}
        other = busy - counts['task-clock']
        if other <= OTHER_LIMIT_MS:
            return [statistics.median(samples), cold, wall, *(counts[e] for e in EVENTS), other, retries]
    raise RuntimeError('other processes keep computing')


output, rounds, executions, threads = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
binaries, queries = sys.argv[5].split(','), sys.argv[6].split(',')
texts = {name: query_text(name) for name in queries}
with open(output, 'x') as handle:
    out = csv.writer(handle)
    out.writerow(['query', 'binary', 'round', 'median_us', 'cold_us', 'wall_ms', *EVENTS, 'other_ms', 'retries'])
    for round_index in range(rounds):
        with idle_machine():
            shift = round_index % len(binaries)
            for name in queries:
                for binary in binaries[shift:] + binaries[:shift]:
                    out.writerow([name, binary, round_index, *start(binary, texts[name], threads, executions)])
        handle.flush()
