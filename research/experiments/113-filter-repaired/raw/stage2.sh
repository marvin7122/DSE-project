#!/usr/bin/env bash
# E113 stage 2: build the code layouts 2 and 3 of main (e113/v-old) and of the change (e113/v-final), with the padding
# of E104; then the ten shapes for packed6, its copy and the three layouts of old and new, 4 rounds with 16 threads and
# 4 with 1; then all of TPC-H, 16 rounds with 16 threads and 4 with 1. Layout 1 is the plain build: packed6 and
# e113-f3. One lock per build and per round.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; e=$PWD/e113; r=results/e113-stage2; [ ! -e $r ] || { echo "error: $r exists"; exit 1; }
mkdir -p $r/shapes $r/tpch

build() { # <name> <source copy> <layout>
  [ ! -e bin/e113-$1 ] || { echo "error: bin/e113-$1 exists"; return 1; }
  rm -rf $e/project; mkdir -p $e/project; cp -r $2/src $2/duckdb_extension $e/project/
  local k=0 bytes file
  for file in $(cd $e/project && ls duckdb_extension/src/*.cpp src/*.cpp | LC_ALL=C sort); do
    k=$((k + 1)); bytes=$((16 * ((37 * $3 + 23 * k) % 61 + 1)))
    sed -i "1i asm(\".pushsection .text.dse_layout_padding_$k,\\\\\"axR\\\\\",@progbits\\\\n.skip $bytes, 0xcc\\\\n.popsection\");" $e/project/$file
  done
  find $e/project -type f -exec touch {} +
  cmake -S src -B $e/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 > $e/build-$1.log 2>&1 && cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1 || { grep -E "error" $e/build-$1.log | head; echo "BUILD FAILED $1"; return 1; }
  cp $e/build-release/duckdb bin/e113-$1; echo "built e113-$1 $(sha256sum bin/e113-$1 | cut -c1-16)"
}
build_all() {
  local layout
  for layout in 2 3; do build old$layout $e/v-old $layout; build new$layout $e/v-final $layout; done
}
locked build_all

binaries="packed6 packed6-control e113-f3 e113-old2 e113-new2 e113-old3 e113-new3"
{ date --iso-8601=seconds; uname -r; uptime; grep . /sys/kernel/mm/transparent_hugepage/{enabled,defrag}; (cd bin && sha256sum $binaries); } > $r/environment.txt

# The order rotates from pair to pair of rounds and turns around in every second round.
turned() { # <round> <name>...
  local round=$1; shift; local order=($(rotated $(((round + 1) / 2)) "$@")) reversed=() i
  if ((round % 2 == 0)); then for ((i = ${#order[@]} - 1; i >= 0; --i)); do reversed+=("${order[$i]}"); done; order=("${reversed[@]}"); fi
  echo "${order[@]}"
}
shapes_round() { # <threads> <round>
  local v
  for v in $(turned $2 $binaries); do ./run_shapes_isolated.sh bin/$v $tpch $1 5 $r/shapes/shapes-$1threads-$v-round$2.csv; done
}
tpch_round() { # <threads> <round>
  local v
  for v in $(turned $2 packed6 packed6-control e113-f3); do
    QUERIES="$(seq -f tpch%g -s ' ' 22)" ./run_total.sh bin/$v $tpch $1 $r/tpch/$v-$1threads-round$2.csv
  done
}
for round in 1 2 3 4; do locked shapes_round 16 $round; locked shapes_round 1 $round; done
for round in $(seq 16); do locked tpch_round 16 $round; if ((round % 4 == 0)); then locked tpch_round 1 $((round / 4)); fi; done
echo "stage 2 measured"
