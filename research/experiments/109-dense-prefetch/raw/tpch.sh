#!/usr/bin/env bash
# E109: all of TPC-H for packed5, its copy and runend, 4 rounds with 16 and with 1 thread, lock per round.
cd ~/autoresearch/duckdb
e110/measure.sh e109/tpch 4 "16 1" "$(seq -f tpch%g -s ' ' 22)" packed5 packed5-control e109-runend; touch e109/DONE_tpch
