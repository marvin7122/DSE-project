"""E116 stage 1: where the start-to-start spread of a query with 16 threads comes from (baseline binary only)."""
import csv, os, sys, tempfile
from common import *

query = query_text(sys.argv[1])


def cpu_seconds():
    fields = [int(x) for x in open('/proc/stat').readline().split()[1:9]]
    return (sum(fields) - fields[3] - fields[4]) / os.sysconf('SC_CLK_TCK')

ONE_HALF = ('taskset', '-c', '0-7,16-23')
CORES = ('taskset', '-c', '0-15')
KEEP = ("SET allocator_flush_threshold = '64GB';", "SET allocator_bulk_deallocation_flush_threshold = '64GB';")
CONDITIONS = {'free': ((), ()), 'one_half': ((), ONE_HALF), 'one_per_core': ((), CORES), 'keep_memory': (KEEP, ()),
              'pin_threads': (("SET pin_threads = 'on';",), ()), 'keep_cores': (KEEP, CORES)}
PIN = ("SET pin_threads = 'on';",)
FIXED = ('setarch', 'x86_64', '-R')
if sys.argv[2] == 'combined':
    CONDITIONS = {'free': ((), ()), 'pin': (PIN, ()), 'pin_keep': (PIN + KEEP, ()), 'pin_keep_noaslr': (PIN + KEEP, FIXED),
                  'cores_keep_noaslr': (KEEP, FIXED + CORES), 'noaslr': ((), FIXED)}
ROUNDS, SAMPLES = 12, 100
out = csv.writer(open(f'{ROOT}/e116/spread-{sys.argv[1]}-{sys.argv[2]}.csv', 'w'))
out.writerow('condition round kind index value'.split())
names = list(CONDITIONS)
for round_index in range(ROUNDS):
    with idle_machine():
        for name in names[round_index % len(names):] + names[:round_index % len(names)]:
            settings, pinning = CONDITIONS[name]
            with tempfile.NamedTemporaryFile(mode='r') as stat:
                counter = ('perf', 'stat', '-x', ';', '-o', stat.name, '-e',
                           'task-clock,context-switches,cpu-migrations,page-faults,cycles', '--')
                before = cpu_seconds()
                cold, samples = timed_start('packed6', query, 16, SAMPLES, settings=settings, prefix=counter + pinning)
                system_seconds = cpu_seconds() - before
                for line in open(stat.name):
                    fields = line.split(';')
                    if len(fields) > 3 and fields[2]:
                        out.writerow([name, round_index, fields[2], 0, fields[0]])
            out.writerow([name, round_index, 'system_busy_ms', 0, 1000 * system_seconds])
            out.writerow([name, round_index, 'cold', 0, cold])
            out.writerows([name, round_index, 'sample', i, v] for i, v in enumerate(samples))
