#!/usr/bin/env bash
# E098: all measurements, one after the other. DONE_E098 appears at the end.
cd ~/autoresearch/duckdb; rm -f DONE_E098; trap "touch ~/autoresearch/duckdb/DONE_E098" EXIT
mkdir -p results/e098
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; sha256sum bin/packed4; } > results/e098/environment.txt
for part in wrappers profile times verify hugepages caches; do echo "== $part $(date +%T)"; bash e098/$part.sh || echo "FAILED $part"; done
