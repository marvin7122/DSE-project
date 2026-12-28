# E112: value of a round = mean of the executions 1..15; value of a case = median of the rounds. Usage: <directory>
import csv, statistics as s, sys
d = sys.argv[1]
for threads in (16, 1):
    for c in ('packed6-text-true', 'packed6-coded-true', 'e112-rowsmall-text-true', 'e109-small-text-true', 'packed6-text-false', 'packed6-coded-false', 'packed6-brandonly-true', 'packed6-intsonly-true', 'packed6-nocolumn-true'):
        v = [s.mean(1000 * float(x['seconds']) for x in csv.DictReader(open(f'{d}/{c}-{threads}threads-round{r}.csv')) if x['repetition'] != '0') for r in range(1, 5)]
        print(f'{threads:2} threads {c:26} {s.median(v):8.1f} ms (rounds {min(v):.1f}-{max(v):.1f})')
