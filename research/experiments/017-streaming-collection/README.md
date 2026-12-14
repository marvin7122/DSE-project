# E017: streaming stores in the tuple collection

Change: a worker collects two tuples of a partition (one cache line) and writes them to the chunk with non-temporal
stores. Such a store writes the line to memory without reading it first and without keeping it in the cache.

This goes beyond the paper. Birler et al. mention software write-combine buffers, but Section 3.3.1 explains that the
small chunks give a similar effect without the cost of separate buffers.

Source: Intel 64 and IA-32 Architectures Optimization Reference Manual, chapter on cache use (non-temporal stores);
Balkesen, Teubner, Alonso, Özsu, "Main-Memory Hash Joins on Multi-Core CPUs: Tuning to the Underlying Hardware", ICDE
2013 (buffers of one cache line per partition).

Why: E012 shows that the memory bandwidth limits the large build. An ordinary store first reads the cache line, 32 bytes
per tuple in the collection.

Expectations, written before the measurement:

1. 7'207'200 tuples, 8 threads: the build reads about 32 bytes less per tuple (156 to about 124) and gets faster, by 10 %
   or more.
2. 720'720 tuples, the size of the KPIs: uncertain. The partitioned tuples (23 MB) partly stay in the L3 cache today; a
   streaming store sends them all to memory, so the construction has to read them back. `build_parallel8` may get worse.
3. The probes stay the same.

Decision: the rule of the protocol on the KPIs. A gain only for large tables does not count as "kept"; it would become
a new item with a switch by size.

## Result: rejected

The KPIs (720'720 tuples, `ab.csv`): all four builds are worse, `build_parallel8` by 22 %, `build_parallel16` by 6 %,
`build_reused` by 48 % and `build_fresh` by 39 %. The code is reverted; the change is in `streaming-collection.patch`.

By table size, 8 threads on one L3 cache (`traffic.csv`, medians of five rounds):

| Tuples     | ns per tuple, before | after | Change | Bytes read per tuple, before | after |
|------------|------|------|-------|-------|-------|
| 720'720    | 2.45 | 3.05 | +25 % | 78.5  | 89.5  |
| 7'207'200  | 4.16 | 3.56 | -14 % | 156.2 | 109.3 |
| 72'072'000 | 6.73 | 6.35 | -6 %  | 237.2 | 208.1 |

1. Confirmed for 7'207'200 tuples: 14 % less time. The build reads 47 bytes less per tuple, more than the 32 expected;
   the other 15 are not explained.
2. Confirmed as a risk for 720'720 tuples: the build reads and writes more, as expected if tuples that used to stay in
   the L3 cache now go to memory and back.
3. The probes are "same" except for `probe_hit_m1`, which the rule calls 4.0 % better. The change does not touch the
   probe or the layout of the finished table, so this is probably another false positive, see backlog item E019.

Streaming stores pay off only if the partitioned tuples do not fit into the cache. A worker does not know the number of
tuples in advance, but it knows how many it has collected so far, and could switch at a limit: backlog item E021. The KPIs
contain no large table, so the protocol could not accept such a change today: backlog item E020.
