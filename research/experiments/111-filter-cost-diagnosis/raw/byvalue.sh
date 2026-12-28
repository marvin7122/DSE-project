#!/usr/bin/env bash
# E111, added after the timing to test one explanation: `neither` with the output lists of the unfiltered probe loop
# passed by value again, as before C, instead of by reference. Counts instructions, which do not depend on the load.
set -eu; cd ~/autoresearch/duckdb; source e108/common.sh; r=results/e111
source <(sed -n '/^declare -A q=(/,/^names=/p' run_shapes.sh)
python3 -I - <<'EOF'
import shutil

root = "e111/v-byvalue"
for part in ("src", "duckdb_extension"):
    shutil.copytree(f"e111/v-neither/{part}", f"{root}/{part}")
old = """  std::size_t find_in_every_bucket(std::size_t probe_count, GetKey get_key, std::span<std::uint32_t> matched_indices,
                                   const std::array<std::span<std::uint64_t>, kValueCount>& matched_values) const {"""
new = old.replace("const std::array<std::span<std::uint64_t>, kValueCount>& matched_values",
                  "std::array<std::span<std::uint64_t>, kValueCount> matched_values")
path = f"{root}/src/bucket_table.h"
text = open(path).read()
assert text.count(old) == 1, text.count(old)
open(path, "w").write(text.replace(old, new))
EOF
count_all() {
  ./e111/build.sh byvalue
  local name v process
  for name in sparse_one_column sparse_one_null sparse_text; do
    echo "ATTACH '$tpch' AS tpch (READ_ONLY); SET threads = 1; SET unchained_join = true; ${q[$name]};" > e111/query.sql
    for process in 1 2 3; do
      for v in packed4 e111-neither e111-byvalue; do
        perf stat -x , -o e111/counts.txt -e task-clock:u,instructions:u -- bin/$v -readonly db/shapes.duckdb < e111/query.sql > /dev/null 2>&1
        awk -F, -v OFS=, -v label=$name,$v,$process '$1 ~ /^[0-9]/ { print label, $3, $1 }' e111/counts.txt >> $r/byvalue.csv
      done
    done
  done
}
echo "case,binary,process,event,value" > $r/byvalue.csv
locked count_all > $r/byvalue.log
