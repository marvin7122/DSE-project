import csv
import sys

# measure.sh printed the label before every execution, so that the column `repetition` of clue.csv is always 0.
# The rows are in the order of execution, six per process: renumber them in place.
path = sys.argv[1]
rows = list(csv.reader(open(path)))
header, body = rows[0], rows[1:]
assert len(body) % 6 == 0
for start in range(0, len(body), 6):
    process = body[start : start + 6]
    assert len({tuple(row[:5]) for row in process}) == 1
    for repetition, row in enumerate(process):
        row[5] = str(repetition)
csv.writer(open(path, "w"), lineterminator="\n").writerows([header] + body)
