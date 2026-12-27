# E110: find the runs and add them in one pass (idea 65)

Status: in progress. The change, the method and the rules were written before the first timing.

## Question

`DENSE_AGGREGATE` first writes the runs of equal keys of a chunk into a list (`find_runs`) and then adds them in a second loop. In query 18 with 1 thread,
`find_runs` has 20 % of the samples (E098). What does adding each run as soon as it ends save?

## Change

For the common case of one `sum`, the loop that finds the runs adds each run at once; no list is written. Aggregations with other functions, or more than one, keep
the list. Query 18 is such a case (`sum(l_quantity)`, grouped by `l_orderkey`, which is sorted: runs of about 4 rows).

## Method

- Binaries: `packed5` (`main` with E104), a copy of it as control, and the change. Scale factor 10, queries 18, 13 and 15, 1 and 16 threads, 4 rounds with the order
  rotated and turned around, the build lock held for one round; per process 1 execution to warm up and 5 timed ones; the median per round, then over the rounds.
- Only if query 18 passes: the same queries over three code layouts per source (`raw/build.sh`; layout 1 is the plain build), then all of TPC-H, peak memory and the
  checks.

## Rules (fixed before the first timing)

The change is kept if query 18 is at least 3 % faster with 1 thread, beyond the control's spread, as the median over 3 code layouts; queries 13 and 15 and the sum of
TPC-H are at most 1.01 times the baseline with 1 and 16 threads; the peak memory is not higher; all checks are clean. If query 18 gains less than 3 % already with
the plain layout, the idea is closed.
