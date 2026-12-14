# E009: partition large build sides in the single-threaded build as well

Hypothesis: `build_reused_ns_per_tuple` drops by about 30 %, from 13.2 to about 9 ns. `build_fresh_ns_per_tuple` drops
less, because the partitions need 23 MB of additional fresh memory. The probe and parallel KPIs stay the same.

Mechanism: the direct build writes to 8 MB of directory and 23 MB of tuples in random order, so most accesses miss the
L2 cache. After partitioning, each partition touches about 120 KB, which fits into the L2 cache. Partitioning copies
every tuple once more, but writes each partition sequentially. `build_throughput_bench` already measured 8.4 ns per
tuple for one thread with 256 partitions (E006).

Change: the constructor for one thread partitions the build side into pieces of at most 128 KiB of tuples and then runs
the same code as the parallel build. A build side of at most 128 KiB is built directly.

Source: Birler et al., DaMoN 2024, Section 4 (partitions that do not fit into the lower-level caches slow down the copy).

Result: kept. build_reused -37 % (13.16 to 8.27 ns per tuple), build_fresh -31 % (14.30 to 9.91), all other KPIs the same
(`ab.csv`). The fresh build gained more than expected. The cost is memory: during the build, the partitions hold a second
copy of the build side.
