# E008: prefetch the target range of a partition before the copy

Hypothesis: both parallel build KPIs drop by 5 % or more. The single-threaded builds use one partition of 23 MB, which no
cache holds, so for them the prefetch is skipped and nothing changes.

Mechanism: the copy phase writes the tuples of a partition in random order. The first write to each cache line of the
target range misses all caches and reads the line from memory, and the hardware prefetcher cannot predict the order.
With 256 partitions, the target range of a partition has about 90 KB and fits into the L2 cache (1 MiB on Zen 4). A
sequential pass of write prefetches loads it with many misses in flight before the random writes start.

Source: Chen et al., "Improving Hash Join Performance through Prefetching" (ICDE 2004; also in ACM TODS 2007), for
software prefetching in the partition and build phases of hash joins. The paper of Birler et al. does not prefetch.

Result: rejected, code reverted. Every KPI is the same (`ab.csv`): build_parallel8 -0.4 %, build_parallel16 -1.0 %. The
measured change is in `candidate.patch`. The first writes to the target range are therefore not what limits the copy.
The out-of-order window of the processor may already keep enough misses in flight, or the memory bandwidth may be the
limit; this experiment does not tell which.
