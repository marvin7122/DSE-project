#!/usr/bin/env bash
# E113, diagnosis of `sparse_duplicates` with 1 thread after the rejection. Throwaway builds, none of them a candidate:
#   t1          main with only the indexed write of the probe keys, no filter
#   tm-old/new  main and E113 with timers around `build_table` and `probe_chunk`
# Then samples per symbol of packed6 and e113-f3 for five events, and 8 short rounds of this one query for packed6, its
# copy, e113-f1 (filter, `push_back`), e113-f3 (filter, indexed write), t1 and the timer builds. Lock per step.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; e=$PWD/e113; r=results/e113-diagnosis; mkdir -p $r
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)

python3 -I - <<'EOF'
import shutil


def copy(source, name):
    root = f"e113/v-{name}"
    for part in ("src", "duckdb_extension"):
        shutil.copytree(f"e113/{source}/{part}", f"{root}/{part}")
    return root


def edit(root, path, old, new):
    text = open(f"{root}/{path}").read()
    assert text.count(old) == 1, (root, path, old, text.count(old))
    open(f"{root}/{path}", "w").write(text.replace(old, new))


join = "duckdb_extension/src/physical_unchained_join.cpp"
main = open(f"e113/v-old/{join}").read()
new = open(f"e113/v-final/{join}").read()


def block(text):
    start = text.index("  state.returned_match_count = 0;\n  // Optimization E113") if "Optimization E113" in text \
        else text.index("  state.probe_tuples.clear();\n  state.returned_match_count = 0;\n")
    return text[start:text.index("  using Values = BasicDenseKeyTable<Tuple>::Values;", start)]


edit(copy("v-old", "t1"), join, block(main), block(new))


def add_timers(root):
    # As E111: the time of `build_table` and of `probe_chunk`, printed once per execution of a query with one join.
    header = "duckdb_extension/src/join_table.h"
    edit(root, header, "#include <cstddef>   // std::size_t",
         "#include <atomic>\n#include <chrono>\n#include <cstddef>   // std::size_t\n#include <cstdint>\n#include <cstdio>")
    edit(root, header, "namespace dse {\n", """namespace dse {

struct DiagnosisClock {
  std::atomic<std::uint64_t> build_ns{0}, probe_ns{0}, has_build{0};
  void flush() {
    if (has_build.exchange(0) != 0) {
      std::fprintf(stderr, "TIMERS build_ns=%llu probe_ns=%llu\\n", static_cast<unsigned long long>(build_ns.exchange(0)),
                   static_cast<unsigned long long>(probe_ns.exchange(0)));
    }
  }
  ~DiagnosisClock() { flush(); }
};
inline DiagnosisClock diagnosis_clock{};
struct DiagnosisTimer {
  std::atomic<std::uint64_t>& sum;
  std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
  ~DiagnosisTimer() {
    sum += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
  }
};
""")
    edit(root, "duckdb_extension/src/join_table.cpp", "  if (key_range.has_value() && Basic",
         "  diagnosis_clock.flush();\n  diagnosis_clock.has_build = 1;\n"
         "  const DiagnosisTimer timer{diagnosis_clock.build_ns};\n  if (key_range.has_value() && Basic")
    edit(root, join, "  if (has_unique_matches(table, join_type)) {",
         "  const DiagnosisTimer timer{diagnosis_clock.probe_ns};\n  if (has_unique_matches(table, join_type)) {")


add_timers(copy("v-old", "tm-old"))
add_timers(copy("v-final", "tm-new"))
EOF

build() { # <name>
  [ ! -e bin/e113-$1 ] || { echo "error: bin/e113-$1 exists"; return 1; }
  rm -rf $e/project; mkdir -p $e/project; cp -r $e/v-$1/src $e/v-$1/duckdb_extension $e/project/
  find $e/project -type f -exec touch {} +
  cmake -S src -B $e/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DOVERRIDE_GIT_DESCRIBE=v2.0.1-0-g8d78114e90 -DDUCKDB_EXTENSION_CONFIGS=$e/project/duckdb_extension/extension_config.cmake -DBUILD_UNITTESTS=OFF -DENABLE_EXTENSION_AUTOLOADING=0 -DENABLE_EXTENSION_AUTOINSTALL=0 > $e/build-$1.log 2>&1 && cmake --build $e/build-release -j 30 >> $e/build-$1.log 2>&1 || { grep -E "error" $e/build-$1.log | head; echo "BUILD FAILED $1"; return 1; }
  cp $e/build-release/duckdb bin/e113-$1; echo "built e113-$1"
}
build_all() { build t1; build tm-old; build tm-new; }
locked build_all

echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[sparse_duplicates]};" > $e/query.sql
sample() {
  local v
  for v in packed6 e113-f3; do
    perf record -o $e/samples.data -e cycles:u,instructions:u,L1-dcache-load-misses:u,cache-misses:u,dTLB-load-misses:u -F 8000 -- bin/$v -readonly db/shapes.duckdb < $e/query.sql > /dev/null 2>&1
    perf report -i $e/samples.data --no-children -g none -F period,symbol --percent-limit 0.3 2> /dev/null | cut -c1-220 | sed -E 's/[ \t]+$//' > $r/samples-$v.txt
    rm -f $e/samples.data
  done
}
locked sample

binaries="packed6 packed6-control e113-f1 e113-f3 e113-t1 e113-tm-old e113-tm-new"
time_round() { # <round>
  local v
  for v in $(rotated $1 $binaries); do
    { printf "ATTACH '%s' AS tpch (READ_ONLY);\nSET threads = 1;\n" $tpch
      for repetition in 0 1 2 3 4 5; do for setting in true false; do
        printf '.timer off\nSET unchained_join = %s;\n.output\n.print @%s\n.output /dev/null\n.timer on\n%s;\n.timer off\n.output\n' $setting $setting "${q[sparse_duplicates]}"
      done; done; } | bin/$v -readonly db/shapes.duckdb 2>&1 |
      awk '/^@/ { setting = substr($0, 2) } /Run Time/ && setting == "true" { for (i = 1; i < NF; ++i) if ($i == "real") print "total", $(i + 1) } /^TIMERS/' |
      awk -v OFS=, -v label=$v,$1 '/^total/ { print label, "total", totals++, $2 } /^TIMERS/ { split($2, b, "="); split($3, p, "="); print label, "build", builds, b[2] / 1e9; print label, "probe", builds++, p[2] / 1e9 }' >> $r/times.csv
  done
}
echo "binary,round,phase,repetition,seconds" > $r/times.csv
for round in 1 2 3 4 5 6 7 8; do locked time_round $round; done
echo "diagnosis done"
