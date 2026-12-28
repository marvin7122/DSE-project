#!/usr/bin/env bash
# E112: measure composite.py, lock per round.
cd ~/autoresearch/duckdb; trap "touch ~/autoresearch/duckdb/e112/DONE5" EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
flock 9; python3 -I e112/composite.py check; flock -u 9; sleep 5
for threads in 1 16; do for round in 1 2 3 4; do
  flock 9; until awk '{ exit !($1 < 1.5) }' /proc/loadavg; do sleep 10; done; echo "start threads=$threads round=$round $(date +%T)"
  python3 -I e112/composite.py run $round $threads
  flock -u 9; sleep 5
done; done
python3 -I e112/composite.py evaluate
