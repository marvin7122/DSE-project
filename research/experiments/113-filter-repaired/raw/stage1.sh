#!/usr/bin/env bash
# E113 stage 1: check the results against DuckDB's join, then measure as E108 did (its cases, shapes, queries and
# memory runs, one lock per round), with packed6, the control and form 3 of the gate.
cd ~/autoresearch/duckdb
SERIES=e113 CHECKED="packed6 e113-f3" ./e108/check.sh
SERIES=e113 TIMED="packed6 packed6-control e113-f3" ./e108/measure.sh
