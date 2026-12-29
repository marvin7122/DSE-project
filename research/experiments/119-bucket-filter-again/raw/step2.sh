#!/usr/bin/env bash
# Runs on the server. E119, step 2: build the candidate (main, E115's source and E113's filter) once, then compare
# instructions, cycles and the machine code of the match loops with bin/e115-final, which is main and E115's source.
set -euo pipefail
cd ~/autoresearch/duckdb
e=$PWD/e119
tpch=$HOME/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb
lock=$HOME/autoresearch/dse-build/build.lock

[ ! -e bin/e119-cand ] || { echo "error: bin/e119-cand exists" >&2; exit 1; }
rm -rf $e/project; mkdir -p $e/project; cp -r $e/v-cand/src $e/v-cand/duckdb_extension $e/project/
find $e/project -type f -exec touch {} +
(
  flock 9
  echo "build starts $(date +%T)"
  cmake -S src -B $e/build-release -G Ninja -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DBUILD_UNITTESTS=OFF \
    -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 -DCMAKE_BUILD_TYPE=Release \
    -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake > $e/build.log 2>&1
  cmake --build $e/build-release -j 30 >> $e/build.log 2>&1
  cp $e/build-release/duckdb bin/e119-cand
  echo "build ends $(date +%T)"
) 9>> $lock
sleep 5

source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
(
  flock 9
  echo "shape binary repetition event count"
  for name in sparse_duplicates sparse_ten_percent_match dense_duplicates dense_skewed; do
    echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$name]};" > $e/query.sql
    for repetition in 1 2 3; do
      for v in e115-final e119-cand; do
        perf stat -x , -o $e/counts.txt -e instructions:u,cycles:u -- bin/$v -readonly db/shapes.duckdb \
          < $e/query.sql > $e/answer-$name-$v.txt 2>&1
        awk -F, -v p="$name $v $repetition" '$3 ~ /^(instructions|cycles)/ { print p, $3, $1 }' $e/counts.txt
      done
    done
    cmp $e/answer-$name-e115-final.txt $e/answer-$name-e119-cand.txt || echo "ANSWERS DIFFER $name"
  done
) 9>> $lock > $e/counts.log
sleep 5

# The symbols with the match loops, without addresses, so that only a change of the instructions shows.
for v in e115-final e119-cand; do
  objdump -d --no-show-raw-insn -C bin/$v | awk '
    /^[0-9a-f]+ <.*>:$/ { keep = ($0 ~ /list_matches</); name = $0; sub(/^[0-9a-f]+ /, "", name); if (keep) print "== " name; next }
    keep && /^ +[0-9a-f]+:/ { sub(/^ +[0-9a-f]+:\t/, ""); print }' > $e/loops-$v.txt
  sed -E 's/[0-9a-f]+ <([^>]*)>/<\1>/g; s/0x[0-9a-f]+\(%rip\)/(%rip)/g; s/ +# .*//' $e/loops-$v.txt > $e/loops-$v.normalised
  awk '/^== /{name=$0; next} {n[name]++} END {for (s in n) print n[s], substr(s, 4, 150)}' $e/loops-$v.txt | sort -k2 > $e/sizes-$v.txt
done
echo "symbols: $(grep -c '^==' $e/loops-e115-final.txt) without, $(grep -c '^==' $e/loops-e119-cand.txt) with the filter"
diff $e/sizes-e115-final.txt $e/sizes-e119-cand.txt && echo "same instruction counts per symbol" || true
echo "differing lines: $(diff $e/loops-e115-final.normalised $e/loops-e119-cand.normalised | grep -c '^[<>]' || true)"
awk 'NR > 1 { s[$1 " " $4 " " $2] += $5 } END { for (k in s) { split(k, a, " "); if (a[3] == "e115-final") printf "%s %s %.4f\n", a[1], a[2], s[a[1] " " a[2] " e119-cand"] / s[k] } }' $e/counts.log | sort
echo "step 2 done"
