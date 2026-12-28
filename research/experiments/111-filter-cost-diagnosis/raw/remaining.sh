#!/usr/bin/env bash
# E111: the builds that were still missing, in one hold of the lock (each takes about 20 s, a wait for the other
# agent's round about 15 minutes), then the measurement with its lock per round.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh
build_all() { local v; for v in "$@"; do ./e111/build.sh $v; done; }
missing=""; for v in base-l2 base-l3 c-l2 c-l3 built neither t-base t-c t-built t-neither; do [ -e bin/e111-$v ] || missing="$missing $v"; done
locked build_all $missing
./e111/measure.sh
