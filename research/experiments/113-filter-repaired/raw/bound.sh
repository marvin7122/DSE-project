#!/usr/bin/env bash
# E113, throwaway bound for a remedy, no candidate: the test `join_type == SEMI` of each match becomes a compile-time
# property of the loop, so that the match loop does not depend on the compiler moving the test out of it.
#   x0  main with only this change       x1  E113 with only this change
# Then instructions and cycles, and 8 short rounds of four shapes. Lock per step.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; e=$PWD/e113; r=results/e113-diagnosis
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)

python3 -I - <<'EOF'
import shutil

for source, name in (("v-old", "x0"), ("v-final", "x1")):
    root = f"e113/v-{name}"
    for part in ("src", "duckdb_extension"):
        shutil.copytree(f"e113/{source}/{part}", f"{root}/{part}")
    path = f"{root}/duckdb_extension/src/physical_unchained_join.cpp"
    text = open(path).read()
    start = text.index("  const auto append_match = [&state, &match_count, &spans, join_type](")
    end = text.index("  state.match_count = match_count;\n}", start)
    loop = text[start:end]
    for old, new in (
        ("[&state, &match_count, &spans, join_type](", "[&state, &match_count, &spans]("),
        ("    if (join_type == duckdb::JoinType::SEMI && match_count > 0 && spans.rows[match_count - 1] == row) {\n"
         "      return;\n    }\n",
         "    if constexpr (decltype(once_per_row)::value) {\n"
         "      if (match_count > 0 && spans.rows[match_count - 1] == row) {\n        return;\n      }\n    }\n"),
    ):
        assert loop.count(old) == 1, (name, old, loop.count(old))
        loop = loop.replace(old, new)
    loop = ("  const auto probe = [&](auto once_per_row) {\n" + loop + "  };\n"
            "  if (join_type == duckdb::JoinType::SEMI) {\n    probe(std::true_type{});\n  } else {\n"
            "    probe(std::false_type{});\n  }\n")
    open(path, "w").write(text[:start] + loop + text[end:])
EOF

build() { # <name>
  [ ! -e bin/e113-$1 ] || { echo "error: bin/e113-$1 exists"; return 1; }
  rm -rf $e/project; mkdir -p $e/project; cp -r $e/v-$1/src $e/v-$1/duckdb_extension $e/project/
  find $e/project -type f -exec touch {} +
  cmake -S src -B $e/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 > $e/build-$1.log 2>&1 && cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1 || { grep -E "error" $e/build-$1.log | head; echo "BUILD FAILED $1"; return 1; }
  cp $e/build-release/duckdb bin/e113-$1; echo "built e113-$1"
}
build_both() { build x0; build x1; }
locked build_both

binaries="packed6 packed6-control e113-f3 e113-x0 e113-x1"
shapes="sparse_duplicates sparse_ten_percent_match dense_duplicates dense_skewed"
count() {
  local v shape
  echo "shape,binary,event,value" > $r/bound-counts.csv
  for shape in $shapes; do
    echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$shape]};" > $e/query.sql
    for v in $binaries; do
      perf stat -x , -o $e/counts.txt -e instructions:u,cycles:u -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1
      awk -F, -v OFS=, -v label=$shape,$v '$1 ~ /^[0-9]/ { print label, $3, $1 }' $e/counts.txt >> $r/bound-counts.csv
    done
  done
}
locked count
time_round() { # <round>
  local v shape
  for shape in $shapes; do
    for v in $(rotated $1 $binaries); do
      { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 1;\nSET unchained_join = true;\n.output /dev/null\n.timer on\n" $tpch
        for repetition in 0 1 2 3 4 5; do echo "${q[$shape]};"; done; } | bin/$v -readonly db/shapes.duckdb 2>&1 |
        awk -v OFS=, -v label=$shape,$v,$1 '/Run Time/ { for (i = 1; i < NF; ++i) if ($i == "real") print label, n++ + 0, $(i + 1) }' >> $r/bound-times.csv
    done
  done
}
echo "shape,binary,round,repetition,seconds" > $r/bound-times.csv
for round in 1 2 3 4 5 6 7 8; do locked time_round $round; done

python3 -I - $r <<'EOF'
import collections
import csv
import statistics
import sys

runs = collections.defaultdict(list)
for row in csv.DictReader(open(f"{sys.argv[1]}/bound-times.csv")):
    if int(row["repetition"]) != 0:
        runs[(row["shape"], row["binary"], int(row["round"]))].append(float(row["seconds"]))
medians = {key: statistics.median(values) for key, values in runs.items()}
for shape, binary in dict.fromkeys((shape, binary) for shape, binary, _ in medians):
    ratios = [medians[(shape, binary, n)] / medians[(shape, "packed6", n)] for n in range(1, 9)]
    value = statistics.median(medians[(shape, binary, n)] for n in range(1, 9))
    print(f"{shape:26} {binary:16} {value * 1000:6.1f} ms  / packed6: {statistics.median(ratios):.4f} "
          f"[{min(ratios):.3f} {max(ratios):.3f}]")
for row in csv.DictReader(open(f"{sys.argv[1]}/bound-counts.csv")):
    print(row["shape"], row["binary"], row["event"], f"{float(row['value']) / 1e6:,.0f}M")
EOF
echo "bound measured"
