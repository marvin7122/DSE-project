# E007: chained table with an atomic parallel build

Change: the competitor now follows Section 3.4 and Figure 11 of Birler et al.: a bucket head holds the address of the
last linked entry, and the workers link entries with an atomic exchange and an atomic `or`, without partitioning. It
uses the same array type as the unchained table, so both tables have huge pages without `GLIBC_TUNABLES`.

Result for the unchained table (`ab.csv`): all KPIs are the same.

Result for the chained probe (`figure3_multiplicity.csv`, one run): 75.3 ns per probe at 16 matches, where the
earlier version with positions took 92.3 ns (`../010-figures`). The unchained table takes 18.6 ns, so it is 4.0 times as
fast, not 5.1 times as reported for the weaker competitor.

Result for the build throughput (`build_throughput.csv`, median of 21 builds), in GB/s; unchained with its best
partition count:

| Threads   | 1   | 2   | 4    | 8    | 16   | 32   |
|-----------|-----|-----|------|------|------|------|
| Chained   | 4.7 | 8.0 | 12.3 | 17.3 | 10.6 | 10.6 |
| Unchained | 3.8 | 6.4 | 9.9  | 12.9 | 11.5 | 10.6 |

This does not reproduce Figure 12, where the unchained build scales better than the chained one up to 8 threads and the
chained build needs 32 threads for the same throughput. Known differences that could explain it, none of them tested:

- The benchmark copies from one contiguous array of known size. The chained build therefore writes its entries directly
  to their final place, while the paper collects a stream of tuples through its bump allocators.
- The unchained build writes every tuple twice, the chained build once.
- The processor is a Zen 4 with faster memory, the paper's a Zen 3 (5950X).

The drop of the chained build from 8 to 16 threads coincides with the use of the second core complex, whose cores have
an L3 cache of their own. That the atomic operations between the two caches cause it is a guess.

The concurrent code was tested with ThreadSanitizer on the server: 17 tests passed, no report.
