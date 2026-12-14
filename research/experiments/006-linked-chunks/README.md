# E006: link the small chunks instead of listing them in a vector

Hypothesis: `build_parallel16_ns_per_tuple` drops by more than half and `build_parallel8_ns_per_tuple` by 10 % or more;
all other KPIs stay the same.

Mechanism: each partition of each worker kept its chunks in a `std::vector`, which calls the global allocator whenever
it grows. `perf record` on `build_throughput_bench` after E005 showed that about 70 % of all samples lie in the
kernel, and that 94 % of those come from the lock of `malloc`, reached through `operator new` in the collection, and
`strace` counted 78'000 `futex` calls. The number of these calls grows with workers times partitions, which matches
the slowdown of E005.

Change: a small chunk holds 127 tuples and the link to the next chunk of its partition, as in the paper.

The benchmark makes all threads share one `malloc` arena so that they reuse memory. With glibc's default of several
arenas, the old version competes less for the lock, so the gain outside of this benchmark may be smaller.

Source: Birler et al., DaMoN 2024, Section 3.3.1.

Result: kept. build_parallel16 -58 % (7.06 to 2.99 ns per tuple), build_parallel8 -26 % (3.32 to 2.46), all other KPIs
the same (`ab.csv`).

`build_throughput.csv` (21 repetitions): the peak rises from 11.6 to 13.0 GB/s, with 8 threads and 256 partitions. More
than 8 threads do not help, as in Figure 12 of the paper. With 4'096 partitions and more, collection is still slow: the
partitions are then smaller than one small chunk per worker, so most of the memory that is touched stays empty.
