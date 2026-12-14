# E021: streaming stores only for build sides that exceed the cache

Change: a worker writes its tuples with ordinary stores as long as the collected tuples of all workers can stay in the L3
cache, and with non-temporal stores afterwards. The number of tuples is unknown while they arrive (Birler et al., Section
3.3.1), so every worker decides by the memory that it has used itself: its share of one L3 cache of 32 MiB, which is
4 MiB with 8 or more workers.

Why: in E017, streaming stores made a build of 7'207'200 tuples 14 % faster, because the processor no longer reads each
cache line before it overwrites it. They made the build of 720'720 tuples slower, because its tuples left the cache.

Source: as for E017, Balkesen et al., ICDE 2013, and the Intel Optimization Reference Manual. The switch is an idea of this
project; the limit comes from the cache size of the benchmark server and is not tuned.

Expectations, written before the measurement:

1. `build_parallel8_large`: about 12 % faster. Each worker collects 29 MB and writes the first 4 MiB as before, so a
   seventh of the gain of E017 is lost.
2. All other KPIs: same. No worker reaches its limit with 720'720 tuples (1.4 to 23 MB against 4 to 32 MiB).

## Result: kept

`ab.csv`, 9 rounds: `build_parallel8_large` takes 10.7 % less time (4.23 to 3.78 ns per tuple). All other KPIs are "same".

1. Confirmed: the gain is close to the expected 12 %.
2. Confirmed by the rule, with a reservation: the four builds of 720'720 tuples are 0.4 to 1.7 % slower. Each change is
   below the threshold of 4 %, but all four have the same sign in both runs, so a small real cost is likely. Candidates are the test of
   the write mode for every tuple and the additional parallel step at the end of the collection; neither was measured.

The limit of 32 MiB is the L3 cache of the benchmark server, written as a constant. On another machine it would have to
change. ThreadSanitizer on the server: 18 tests passed, no report.

This is the second run. The commit hook rejected the first one, because the commit changed a comment line in a test; the
line was restored and everything measured again. The first run gave -10.6 % for the large build and +1.1 to +2.4 % for the
small ones, with the same verdicts. ThreadSanitizer ran before that restoration, which changed only the comment.
