#!/usr/bin/env bash
# E119 stage 1, on the server in ~/autoresearch/duckdb: check the results against DuckDB's join, then measure as E108
# did (its cases, ten shapes, TPC-H Q9 and Q20 and peak memory, one lock per round) with the baseline, its copy and the
# candidate, all of code layout 1.
cd ~/autoresearch/duckdb
[ -e bin/e119-control ] || cp bin/e115-final bin/e119-control
SERIES=e119 CHECKED="e115-final e119-cand" ./e108/check.sh
SERIES=e119 TIMED="e115-final e119-control e119-cand" ./e108/measure.sh
python3 -I e119/analyze.py results/e119 | tee e119/result-stage1.txt
