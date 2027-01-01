#!/usr/bin/env bash
# E126: build bin/e126-a and bin/e126-b, one throwaway per idea, and run compare_joins.sh with each. One hold of the
# build lock per build and one per run of the comparisons.
cd ~/autoresearch/duckdb
trap 'touch ~/autoresearch/duckdb/e126/DONE_build' EXIT
source e122/functions.sh
e=$PWD/e126; mkdir -p $e/checks
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
for idea in ${@:-a b}; do  # A failed build is repeated with its idea as the argument.
  flock 9
  build e126-$idea $e/v-$idea 1 || exit 1
  flock -u 9; sleep 5
  flock 9
  work=$(mktemp -d /tmp/e126-release-XXXX)
  $e/v-$idea/duckdb_extension/test/compare_joins.sh $PWD/bin/e126-$idea $work > $e/checks/release-$idea.txt 2>&1
  echo "e126-$idea: $(grep failures $e/checks/release-$idea.txt), $(grep -c ^ok $e/checks/release-$idea.txt) ok"
  grep FAILED $e/checks/release-$idea.txt | head
  rm -rf $work; flock -u 9; sleep 5
done
rm -rf $e/build-release $e/project-release
echo "build and checks done"
