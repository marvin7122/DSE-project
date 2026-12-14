# E016: size of the small chunks and of the partitions

Question: two constants of the build were chosen without a measurement. Are there better values?

- `kSmallChunkBytes` = 4 KiB: the memory that a partition receives at a time. Small chunks mean more links and more calls
  for a new chunk; large ones leave more memory unused at the end of every partition and spread the partitions over more
  pages.
- `kLargestPartitionByteCount` = 128 KiB: the mean partition size in the build with one thread, from which the partition
  count follows. (The parallel KPIs use a fixed partition count; `build_throughput_bench` sweeps it.)

Method: a sweep with the KPI benchmark, 5 interleaved runs per variant: chunks of 1, 2, 4, 8 and 16 KiB, and partitions of
32, 64, 128, 256 and 512 KiB, each with the other constant unchanged. The sweep only selects candidates.

Decision, fixed before the measurement: a variant is a candidate if the sweep shows at least one build KPI 4 % better
than today and none 4 % worse. The best candidate of each constant then gets its own A/B comparison under the protocol.
Without a candidate, the constants stay.

Expectation: no candidate. 4 KiB is one page and 128 KiB fits well into the L2 cache of 1 MiB; neighboring values should
differ by less than 4 %.

## Result

Change of the median against today's values (`sweep.csv`, 5 runs per variant):

| Build KPI         | Chunk 1 KiB | 2 KiB | 8 KiB | 16 KiB | Partition 32 KiB | 64 KiB | 256 KiB | 512 KiB |
|-------------------|--------|--------|-------|-------|--------|-------|-------|--------|
| `fresh`           | +22.4 % | +7.2 % | -4.9 % | -8.4 % | +9.5 % | +3.9 % | -1.4 % | -1.1 % |
| `reused`          | +5.5 % | +0.4 % | -2.9 % | -5.0 % | +11.5 % | +7.5 % | +1.4 % | +21.1 % |
| `parallel8`       | +7.2 % | +3.3 % | +2.2 % | +3.9 % | | | | |
| `parallel16`      | -5.2 % | -3.6 % | -3.2 % | -3.9 % | | | | |
| `parallel8_large` | +20.0 % | +11.0 % | -1.6 % | -3.0 % | | | | |

The partition size does not affect the parallel KPIs (all within 1.1 %), because they use a fixed partition count.

- Partition size: no candidate, 128 KiB stays.
- Chunk size: 8 KiB and 16 KiB are candidates, against the expectation. 16 KiB has the larger gains and gets the A/B
  comparison, experiment 022.
