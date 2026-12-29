#!/usr/bin/env bash
# E113 instruction gate: gate.sh <form>. e113/v-<form> holds `src` and `duckdb_extension` of the form. Build it as
# bin/e113-<form>, and once more without the filter writes of the build (e113-<form>-nowrites, which is right only
# where every probe row matches), and count user-space instructions of one execution per case, 1 thread, against
# packed6. One hold of the build lock, so that nothing disturbs the other agent's measurements.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; form=$1; e=$PWD/e113; r=results/e113; mkdir -p $r
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)

build() { # <name> <source copy>
  [ ! -e bin/e113-$1 ] || { echo "error: bin/e113-$1 exists"; return 1; }
  rm -rf $e/project; mkdir -p $e/project; cp -r $2/src $2/duckdb_extension $e/project/
  find $e/project -type f -exec touch {} +
  cmake -S src -B $e/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 > $e/build-$1.log 2>&1 && cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1 || { grep -E "error" $e/build-$1.log | head; echo "BUILD FAILED $1"; return 1; }
  cp $e/build-release/duckdb bin/e113-$1; echo "built e113-$1 $(sha256sum bin/e113-$1 | cut -c1-16)"
}

gate() {
  rm -rf $e/v-$form-nowrites; cp -r $e/v-$form $e/v-$form-nowrites
  sed -i '/filters_\.add(bucket_index/d; /filters_\.clear(partition_index/d' $e/v-$form-nowrites/src/bucket_table.cpp
  build $form $e/v-$form; build $form-nowrites $e/v-$form-nowrites
  echo "case,binary,instructions" > $r/gate-$form.csv
  local name v db
  for name in "${names[@]}" synthetic_8m; do
    if [ $name = synthetic_8m ]; then echo "SET threads = 1; SET unchained_join = true; $(query narrow 8053064 100);" > $e/query.sql; db=$database
    else echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$name]};" > $e/query.sql; db=db/shapes.duckdb; fi
    for v in packed6 e113-$form e113-$form-nowrites; do
      perf stat -x , -o $e/counts.txt -e instructions:u -- bin/$v -readonly $db < $e/query.sql > $e/answer-$v.txt 2>&1
      awk -F, -v OFS=, -v label=$name,$v '$1 ~ /^[0-9]/ { print label, $1 }' $e/counts.txt >> $r/gate-$form.csv
    done
    cmp -s $e/answer-packed6.txt $e/answer-e113-$form.txt || echo "WRONG RESULT $name"
  done
  for v in packed6 e113-$form; do
    echo "$v emplace_back<ProbeTuple> out of line: $(nm -C bin/$v | grep -c 'emplace_back<dse::ProbeTuple>(dse::ProbeTuple&&)')"
  done
}
locked gate
python3 -I - $r/gate-$form.csv $form <<'EOF'
import csv
import sys

counts = {(row["case"], row["binary"]): int(row["instructions"]) for row in csv.DictReader(open(sys.argv[1]))}
form = sys.argv[2]
print("case | packed6 | form | form/packed6 | without filter writes/packed6 | filter writes in millions")
for case in dict.fromkeys(case for case, _ in counts):
    old, new, bare = (counts[case, b] for b in ("packed6", f"e113-{form}", f"e113-{form}-nowrites"))
    print(f"{case} | {old:,} | {new:,} | {new / old:.4f} | {bare / old:.4f} | {(new - bare) / 1e6:.0f}")
EOF
