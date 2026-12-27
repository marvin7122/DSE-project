#!/usr/bin/env bash
# E098: the hottest instructions of our hottest functions, from the recorded samples of profile.sh. Not a measurement.
cd ~/autoresearch/duckdb; r=results/e098; out=$r/annotate.txt; : > $out
annotate() { # <recording> <event> <pattern of the function> [second pattern]
  local name
  name=$(awk -v e="$2" '/^# Samples/ { on = index($0, "\x27" e "\x27") > 0 } on' $r/report/$1.txt | grep -F -- "$3" | grep -F -- "${4:-$3}" |
    head -1 | sed 's/^ *[0-9]* *\[.\] //; s/ *$//')
  [ -n "$name" ] || { echo "== $1 $3: not found" >> $out; return; }
  echo "== $1, event $2: ${name:0:200}" >> $out
  # The 14 instructions with most samples of this event, with the three lines before each (source of the wait).
  perf annotate -i $r/data/$1.data --stdio --no-source -s "$name" 2> /dev/null |
    awk -v e="$2" '/Percent \|/ { on = index($0, e) > 0 } on && /^ *[0-9]+\.[0-9]+ :/ { n++; p[n] = $1 + 0; t[n] = $0 }
      END { for (k = 0; k < 10; ++k) { best = 0; for (i = 1; i <= n; ++i) if (p[i] > p[best]) best = i; if (!best || p[best] < 2) break
          printf "-- %.1f %%\n", p[best]; for (j = best - 3; j <= best; ++j) if (j > 0) print substr(t[j], 1, 110); p[best] = 0 } }' >> $out
}
annotate sparse_one_column-16 cycles collect_ranges_in_parallel
annotate sparse_one_column-16 cycles ::build_partition
annotate sparse_one_column-1 cycles ::find_unique_matches
annotate sparse_duplicates-16 cycles build_slot
annotate dense_duplicates-16 cycles place_grouped_values
annotate dense_duplicates-1 cycles for_each_match_batched
annotate dense_orders_three_columns-1 cycles read_packed_values
annotate dense_orders_three_columns-16 cycles place_unique_values
annotate tpch18-16 cycles PhysicalDenseAggregate::Sink
annotate tpch18-16 cycles find_runs
annotate tpch9-1 cycles PhysicalUnchainedJoin ::ExecuteInternal
annotate tpch9-1 ls_l1_d_tlb_miss.all_l2_miss PhysicalUnchainedJoin ::ExecuteInternal
annotate tpch21-16 cycles visit_matches
annotate tpch21-16 cycles PackedKeys::add_column
wc -l $out
