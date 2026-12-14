# E026: prefetch the target range of a partition, measured again

Change: the same as in E008, adapted to the generic tuple size: before the tuples of a partition are copied to their
slots in random order, a sequential pass asks the processor to load the target range for writing, if it has at most
512 KiB (half of the L2 cache).

Why again: E008 was rejected by a rule that needed a gain of 2 %, with 5 rounds. Its `build_parallel16` was 1.0 % faster.
Since E025 a reliable gain of any size counts. Since E009 the single-threaded build uses partitions as well, so the
prefetch now reaches four more cases than in E008.

Source: Chen et al., "Improving Hash Join Performance through Prefetching", ICDE 2004.

Expectations, written before the measurement: `build_parallel16` about 1 % faster, the other parallel builds the same. No
expectation for the single-threaded builds: they have the memory bandwidth to themselves, so the prefetch can help them
more, but the processor may already overlap enough cache misses.

## Result: kept

`ab.csv`, 9 rounds: `build_reused` 6.1 % faster (8.06 to 7.57 ns per tuple). `build_fresh` is 3.2 % slower (9.27 to 9.56), which
the rule reports as "slower" but does not forbid. All other KPIs are the same.

- Refuted: `build_parallel16` does not get faster (+1.0 %, "same"). The -1.0 % of E008 was noise.
- The gain is in a case that E008 could not see, because the single-threaded build had no partitions then.
- Why fresh memory gets slower was not measured. There, the first access to a page is now a prefetch instead of a write.

Keeping it favors a process that reuses its memory over one that returns it to the kernel. The paper describes the
former: Umbra keeps its memory (Section 3.5).
