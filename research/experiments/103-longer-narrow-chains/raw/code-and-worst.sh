#!/usr/bin/env bash
# E103: compare the machine code of control and variant, and time the worst case. Takes the build lock itself.
cd ~/autoresearch/duckdb; source e103/common.sh; r=results/e103-extra; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }; mkdir -p $r

compare() { python3 -I e103/compare_code.py bin/e103-control bin/e103-narrow128 > $r/code.txt 2>&1; }

worst() {
  local v
  for v in control narrow128; do
    g++ -std=c++23 -O3 -DNDEBUG -march=x86-64-v3 -pthread -Ie103/v-$v/src e103/worst.cpp e103/v-$v/src/*.cpp -o e103/worst-$v || return 1
  done
  for round in 1 2 3; do
    for v in control narrow128; do echo "@ $v round=$round"; taskset -c 2 e103/worst-$v; done
  done > $r/worst.txt 2>&1
}

locked compare
locked worst
cat $r/code.txt $r/worst.txt
rm -f e103/worst-control e103/worst-narrow128
