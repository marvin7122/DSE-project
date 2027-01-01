#!/usr/bin/env bash
# E129: the cost of filling the dictionaries for a large build side with few matches. N build rows with one or four long
# texts, a probe side of 20,000,000 rows of which M match. e129-n is e129-a without the limit of build rows.
# 7 rounds, the binaries alternate, each start one cold and 5 counted executions.
set -uo pipefail
d=$HOME/autoresearch/duckdb; e=$d/e129; cd $e
trap 'touch $e/DONE_fill' EXIT
exec 9>> "$HOME/autoresearch/dse-build/build.lock"
sizes="2048 16384 131072 1048576 4194304"
if [ ! -e fill.duckdb ]; then
  flock 9
  for n in $sizes; do
    $d/bin/packed11 fill.duckdb -c "CREATE TABLE build$n AS SELECT i::BIGINT k, 'first text that is not inlined ' || i t1, 'second text that is not inlined ' || i t2, 'third text that is not inlined ' || i t3, 'fourth text that is not inlined ' || i t4 FROM range($n) r(i)" 9>&-
    for m in 1000 $n 20000000; do
      # The first m probe rows match, spread over the build keys; the others have keys above them.
      $d/bin/packed11 fill.duckdb -c "CREATE TABLE IF NOT EXISTS probe${n}_$m AS SELECT (CASE WHEN i < $m THEN (i * 7919) % $n ELSE $n + i END)::BIGINT k FROM range(20000000) r(i)" 9>&-
    done
  done
  flock -u 9; sleep 5
fi
echo "rows,matches,columns,threads,round,binary,execution,microseconds" > fill.csv
for threads in 1 16; do
  for round in 1 2 3 4 5 6 7; do
    flock 9
    for n in $sizes; do
      for m in 1000 $n 20000000; do
        for columns in 1 4; do
          if [ $columns = 1 ]; then list="sum(length(t1))"; else list="sum(length(t1)), sum(length(t2)), sum(length(t3)), sum(length(t4))"; fi
          { echo "SET threads = $threads;"; [ $threads = 1 ] || echo "SET pin_threads = 'on';"
            echo ".mode csv"; echo ".headers off"; echo "SELECT 'MARK', epoch_us(now());"
            for i in 0 1 2 3 4 5; do printf ".output /dev/null\nSELECT %s FROM probe%s_%s JOIN build%s USING (k);\n.output\nSELECT 'MARK', epoch_us(now());\n" "$list" $n $m $n; done; } > fill.sql
          order="packed11 e129-n"; ((round % 2)) || order="e129-n packed11"
          for v in $order; do
            $d/bin/$v -readonly fill.duckdb < fill.sql 2> fill.err 9>&- | awk -F, -v p="$n,$m,$columns,$threads,$round,$v" \
              '/^"?MARK"?,/ { gsub(/\r/, ""); if (++c > 2) print p "," c - 2 "," $2 - last; last = $2 }' >> fill.csv
          done
        done
      done
    done
    flock -u 9; sleep 5
  done
done
for n in $sizes; do
  printf "SET threads = 1;\nEXPLAIN SELECT sum(length(t1)) FROM probe%s_1000 JOIN build%s USING (k);\n" $n $n | $d/bin/e129-n -readonly fill.duckdb > fill-plan-$n.txt 9>&-
  DSE_E129_TRACE=1 $d/bin/e129-n -readonly fill.duckdb -c "SELECT sum(length(t1)) FROM probe${n}_1000 JOIN build$n USING (k)" 2>&1 >/dev/null 9>&- | head -2
done
echo "fill done"
