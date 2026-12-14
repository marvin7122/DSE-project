# E015: linking instead of copying large tuples

Question: Birler et al., Section 3.4, link tuples in place (Figure 11) instead of copying them to contiguous storage if
they are very large: "for tuples larger than one cache line, linking can be worth it". From which tuple size on?

Change: the unchained table, the chained table and the partitioned build side become templates over the tuple type; the
existing names stand for the 32-byte tuple. Both kinds of build already exist: the unchained build writes every tuple
twice (collection, copy to the final place), the chained build writes it once and links it. `bench/tuple_size_bench.cpp`
compares both for tuples of 32, 64, 128 and 256 bytes.

Expectations, written before the measurement (720'720 tuples, 8 threads):

1. Build: the advantage of linking grows with the tuple size, because the second copy costs memory bandwidth in
   proportion to it. At 256 bytes, the chained build takes at most half the time of the unchained one.
2. Probe with one match: the difference between the tables does not grow with the tuple size, because a probe reads only
   the cache line with the key.
3. Probe with 16 matches: the advantage of the unchained table shrinks with the tuple size. From 64 bytes on, every tuple
   is a cache line of its own in both tables; the unchained table keeps only the sequential order, which the hardware
   can prefetch.
4. The KPIs stay the same, because the code for 32-byte tuples does not change.

## Result

Medians of three runs (`tuple_size_run*.csv`, each the median of 5 builds or probe passes), in ns per build tuple and per
probe; the unchained build with its best partition count:

| Tuple size | Build, 1 thread: linked / copied | Build, 8 threads: linked / copied | Probe, 1 match: chained / unchained | Probe, 16 matches: chained / unchained |
|-----------|--------------------|--------------------|-------------|--------------|
| 32 bytes  | 7.2 / 9.1 (-21 %)  | 1.9 / 2.6 (-26 %)  | 18.8 / 11.6 | 75 / 20      |
| 64 bytes  | 10.7 / 16.6 (-35 %) | 4.6 / 5.7 (-19 %) | 28.4 / 22.7 | 317 / 79     |
| 128 bytes | 17.0 / 32.1 (-47 %) | 10.5 / 12.4 (-16 %) | 29.6 / 24.4 | 329 / 86   |
| 256 bytes | 24.3 / 65.8 (-63 %) | 17.6 / 24.7 (-29 %) | 29.7 / 25.2 | 319 / 87   |

1. Confirmed for one thread, refuted for 8 threads. Alone, linking saves more the larger the tuple is, 63 % at 256 bytes.
   With 8 threads it saves 16 to 29 %, without a trend, far from the expected half. The reason was not measured. One
   difference between the two builds is that the large unchained build uses streaming stores (E021) and the chained one
   does not.
2. Confirmed: with one match, the unchained table is 4.5 to 7.2 ns faster, and the difference shrinks with the size.
3. Refuted: with 16 matches, the unchained table stays about four times as fast at every size (3.7 to 4.0). The
   sequential order is worth as much as the dense packing.
4. Confirmed: all KPIs are the same (`ab.csv`).

Answer to the question: linking builds faster at every size, also for 32 bytes, so the build alone gives no limit. It
is the number of probes that decides. Calculated from the table for one thread and one match per probe, the copy pays off
once the matching probes per build tuple exceed:

| Tuple size | 32 bytes | 64 bytes | 128 bytes | 256 bytes |
|------------|----------|----------|-----------|-----------|
| Probes per build tuple | 0.3 | 1.0 | 2.9 | 9.2 |

With 16 matches per probe, 0.2 probes per build tuple are enough at 256 bytes. This supports the advice of the paper: above
one cache line, linking can be worth it, if few probes find a match and keys have few duplicates.

Limits: the unchained probe of 32-byte tuples varied between 9.7 and 11.7 ns over the three runs. The benchmark has no
probes without a match, which cost the same in both tables apart from the Bloom filter hits.
