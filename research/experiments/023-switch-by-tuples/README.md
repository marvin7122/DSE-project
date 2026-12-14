# E023: switch to streaming stores by the collected tuples

Change: a worker counts its full small chunks and switches to streaming stores once these hold more than its share of the
L3 cache. Until now it counted the 2 MiB chunks that it had allocated, which also contain the unused ends of the last
chunk of every partition.

Why: E022 made `build_parallel8` 3.7 % slower. With 256 partitions of 16 KiB chunks, a worker allocates at least 4 MiB, its
whole share of the cache, although it collects only 2.9 MB of tuples. It may therefore stream tuples that would fit.

Expectations, written before the measurement:

1. If that is the cause, `build_parallel8` gets 3 to 4 % faster, back to its value before E022.
2. `build_parallel8_large`: same, because the switch comes only slightly later.
3. All others: same.

The first version of this README said that a gain of 3 to 4 % would not be kept, because the rule required 4 %. Experiment
025 changed the rule before any result of this experiment was read. The measurement was then repeated with the new rule.

## Result: rejected

`ab.csv`: `build_parallel8_large` is 8.5 % slower (worse), all other KPIs are the same. The first run (`first-run/`) gave
the same verdicts with +8.1 %. The code is reverted; the change is in `switch-by-tuples.patch`.

1. Refuted: `build_parallel8` does not change (-0.3 %, first run +0.8 %). Streaming too early is not the cause of its
   slowdown in E022. The cause is unknown.
2. Refuted: the switch comes later for the large build, and that costs 8.5 %.

What follows: for a large build, switching later is worse, so switching earlier may be better. The limit of one L3 cache
was never measured: backlog item E027.
