# E028: streaming stores only from 4 workers on

Question: E024 (Figure 12 with the final code) shows that large builds with 1 and 2 threads are 5 to 15 % slower
than in E011, while 4 threads and more are faster. No KPI covers a large build with 1 or 2 threads. Does the loss
come from the streaming stores of E021, which are used for large builds only, and does disabling them for 1 and 2
workers recover it?

Change: two steps, in two commits because the evidence rule forbids harness changes in a `perf` commit.

1. Harness (`harness:` commit): `kpi_bench` also measures `build_parallel1_large_ns_per_tuple` (1 worker) and
   `build_parallel2_large_ns_per_tuple` (2 workers), each with 7'207'200 tuples and 1'024 partitions, as
   `build_parallel8_large_ns_per_tuple` already does with 8 workers (E020). The first build of each measurement
   is not measured, as with the other parallel builds.
2. Performance (`perf:` commit): a worker uses streaming stores only when at least 4 workers collect at the same
   time. With 1 to 3 workers the tuples are written with ordinary stores even beyond the L3 cache.

Why: non-temporal stores skip the read-for-ownership of each cache line (Balkesen et al., ICDE 2013; Intel
Optimization Reference Manual), which pays off when many workers already saturate the memory bandwidth (E012:
8 threads move 54 GB/s). With 1 or 2 workers the bandwidth is far from saturated; the tuples then leave the cache
and the construction reads them back from memory, while the store itself gains nothing. A single worker has the
whole 32 MiB cache for itself, so it stays cached longest, yet it switches first today because its per-worker
limit is largest. The threshold of 4 workers is not tuned: E024 shows the loss at 1 and 2 threads and a gain at 4
threads and more, so the switch follows the sign change of the data.

Expectations, written before the measurement:

1. `build_parallel1_large_ns_per_tuple` and `build_parallel2_large_ns_per_tuple` are about 5 to 15 % faster,
   back to the E011 level.
2. `build_parallel8_large_ns_per_tuple` is unchanged: 8 workers still stream, so the code path is the same.
3. The remaining KPIs are unchanged: the small builds never reach the streaming switch, and the probes do not
   touch the collector.

Method: correctness gate locally, then `run_experiment.sh` on `bench-server` with 9 rounds, reference = the harness
commit, candidate = the harness commit plus the 4-worker switch. Decision rule: as in `PROTOCOL.md` (keep if at
least one KPI is better and none is worse).

## Result: kept

`ab.csv`, 9 rounds: `build_parallel1_large` takes 24.8 % less time (12.66 to 9.52 ns per tuple) and
`build_parallel2_large` 14.8 % less (7.05 to 6.00 ns per tuple). All other KPIs are "same", including
`build_parallel8_large` (+0.1 %).

1. Confirmed and stronger: the gain exceeds the 5 to 15 % loss of E024 and recovers the E011 level, because the
   new KPIs pin the workers to the same CPUs as in Figure 12.
2. Confirmed: 8 workers still stream, so the code path is the same.
3. Confirmed by the rule: no other KPI moves.
