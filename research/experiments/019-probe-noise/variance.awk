# One-way analysis of variance: does the group in column 1 explain the value in column 3? Input: `group,metric,value`.
BEGIN { FS = "," }
{ n[$2, $1]++; sum[$2, $1] += $3; squares[$2] += $3 * $3; total[$2] += $3; count[$2]++; group[$1]; metric[$2] }
END { print "metric,f_value,lowest_group_mean,highest_group_mean"
  for (m in metric) { between = 0; g = 0; low = 1e9; high = 0
    for (c in group) { g++; mean = sum[m, c] / n[m, c]; between += n[m, c] * mean * mean; if (mean < low) low = mean; if (mean > high) high = mean }
    correction = total[m] * total[m] / count[m]
    printf "%s,%.2f,%.3f,%.3f\n", m, ((between - correction) / (g - 1)) / ((squares[m] - between) / (count[m] - g)), low, high } }
