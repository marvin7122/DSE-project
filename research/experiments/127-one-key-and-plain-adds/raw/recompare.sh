#!/usr/bin/env bash
# E127: the comparisons with bin/e127-s1 again, after a change of the test tables only.
source ~/autoresearch/duckdb/e127/functions.sh
r=$e/checks
trap 'touch $e/DONE_recompare' EXIT
lock; rm -rf $e/project-release/duckdb_extension/test; cp -r $e/source/duckdb_extension/test $e/project-release/duckdb_extension/
compare $d/bin/e127-s1 project-release $r/release.txt; unlock
summary release $r/release.txt
grep one_key $r/release.txt | head -40
