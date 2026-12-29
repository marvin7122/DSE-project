"""E113 diagnosis: events per probe key (4 million) from samples-<binary>.txt, split by symbol into probe (the symbol that
holds the join operator's probe), build (the other symbols of the hash table) and the rest of the process."""
import collections
import re
import sys

PROBE_KEYS = 4_000_000
probe = re.compile(r"probe_chunk|ExecuteInternal|for_each_.*match")
build = re.compile(r"Partitioned|build|Build|Sink|Combine|Finalize|collect_ranges|radix|Scatter|allocate|dse::.*HashTable")
for name in ("packed6", "e113-f3"):
    event = None
    sums = collections.defaultdict(collections.Counter)
    for line in open(f"{sys.argv[1]}/samples-{name}.txt"):
        if header := re.match(r"# Samples: .* of event '(.*)'", line):
            event = header.group(1)
        elif (row := re.match(r"\s*(\d+)\s+\[.\] (.*)", line)) and event:
            symbol = row.group(2)
            part = "probe" if probe.search(symbol) else "build" if build.search(symbol) and "dse::" in symbol else "rest"
            sums[event][part] += int(row.group(1))
    for event, parts in sums.items():
        print(f"{name:8} {event:22}", "  ".join(f"{part} {parts[part] / PROBE_KEYS:8.2f}" for part in ("build", "probe", "rest")))
