# Estimate the false-positive rate of the decision rule of `bench/ab_compare.cpp` by the number of runs per side.
# Input: `metric,value` lines of identical runs. Output: CSV rows `runs_per_side,metric,false_positive_percent`.
# Every simulated comparison draws its runs at random without replacement.
BEGIN { FS = ","; srand(1); comparisons = 20000; sizes = split("5 7 9 11 15 21", size, " ") }
{ if (!($1 in count)) metric[++metrics] = $1; value[$1, count[$1]++] = $2 }
function sort(a, n,   i, j, t) { for (i = 2; i <= n; i++) { t = a[i]; for (j = i - 1; j > 0 && a[j] > t; j--) a[j + 1] = a[j]; a[j + 1] = t } }
END {
  print "runs_per_side,metric,false_positive_percent"
  for (s = 1; s <= sizes; s++) for (m = 1; m <= metrics; m++) {
    n = size[s]; total = count[metric[m]]; false_positives = 0
    for (i = 0; i < total; i++) order[i] = i
    for (c = 0; c < comparisons; c++) {
      for (i = 0; i < 2 * n; i++) { j = i + int(rand() * (total - i)); t = order[i]; order[i] = order[j]; order[j] = t }
      for (i = 1; i <= n; i++) { a[i] = value[metric[m], order[i - 1]]; b[i] = value[metric[m], order[n + i - 1]] }
      sort(a, n); sort(b, n); middle = int(n / 2) + 1; change = (b[middle] - a[middle]) / a[middle]
      if ((change <= -0.04 && b[n] < a[middle]) || (change >= 0.04 && b[1] > a[middle])) false_positives++
    }
    printf "%d,%s,%.3f\n", n, metric[m], 100 * false_positives / comparisons
  }
}
