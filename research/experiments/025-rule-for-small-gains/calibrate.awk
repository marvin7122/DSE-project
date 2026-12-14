# Estimate how often a rule without a fixed 4 % threshold calls identical programs "better".
# Rule: median(B) is lower than median(A) by at least FLOOR, and in at most 7 of the 81 pairs of an A run and a B run
# the B run is not the faster one (one-sided rank-sum test, 45 of 48'620 orders = 0.093 % by chance).
# Input: `group,metric,value`. -v mode=same draws both sides from one group, mode=other from two different groups.
# Output: CSV rows `mode,floor_percent,metric,false_better_percent`.
BEGIN { FS = ","; srand(1); comparisons = 20000; floors = split("0 0.5 1 1.5 2 3 4", minimum, " ") }
{ if (!(($1, $2) in count)) { if (!($2 in seen)) { seen[$2]; metric[++metrics] = $2 } if (!($1 in known)) { known[$1]; group[++groups] = $1 } } value[$1, $2, count[$1, $2]++] = $3 }
function sort(a, n,   i, j, t) { for (i = 2; i <= n; i++) { t = a[i]; for (j = i - 1; j > 0 && a[j] > t; j--) a[j + 1] = a[j]; a[j + 1] = t } }
function draw(target, g, m, first, n,   i, j, t, total) { total = count[g, m]
  if (!first) for (i = 0; i < total; i++) order[i] = i
  for (i = first; i < first + n; i++) { j = i + int(rand() * (total - i)); t = order[i]; order[i] = order[j]; order[j] = t; target[i - first + 1] = value[g, m, order[i]] } }
END { for (k = 1; k <= metrics; k++) { m = metric[k]; split("", hits)
    for (c = 0; c < comparisons; c++) { x = 1 + int(rand() * groups); y = x
      if (mode == "other") while (y == x) y = 1 + int(rand() * groups)
      draw(a, group[x], m, 0, 9); draw(b, group[y], m, (x == y) ? 9 : 0, 9)
      pairs = 0; for (i = 1; i <= 9; i++) for (j = 1; j <= 9; j++) if (b[j] >= a[i]) pairs++
      if (pairs > 7) continue
      sort(a, 9); sort(b, 9); change = 100 * (a[5] - b[5]) / a[5]
      for (f = 1; f <= floors; f++) if (change > 0 && change >= minimum[f]) hits[f]++ }
    for (f = 1; f <= floors; f++) printf "%s,%s,%s,%.3f\n", mode, minimum[f], m, 100 * hits[f] / comparisons } }
