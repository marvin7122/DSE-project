# E005: partitioned parallel build

Change: the build side is collected into hash partitions by thread-local three-level bump allocators (Birler et al.,
Figure 9), and every partition is then counted, prefix-summed and copied by one thread (Figure 10). This is a missing
part of the paper, not an optimization, so the A/B run only checks that the single-threaded table did not change.

Result of the A/B run (`ab.csv`): all KPIs are the same.

Result of `build_throughput_bench --repetitions 21` (`build_throughput.csv`), best partition count per thread count:

| Threads | Partitions | Collection, ns/tuple | Construction, ns/tuple | GB/s |
|---------|------------|----------------------|------------------------|------|
| 1       | 256        | 1.97                 | 6.65                   | 3.7  |
| 2       | 256        | 1.49                 | 3.75                   | 6.1  |
| 4       | 256        | 1.37                 | 2.34                   | 8.6  |
| 8       | 64         | 1.11                 | 1.66                   | 11.6 |
| 16      | 16         | 1.45                 | 2.15                   | 8.9  |
| 32      | 16         | 1.64                 | 2.00                   | 8.8  |

- With one thread, the partitioned build (8.6 ns per tuple) is faster than the direct build (13.2 ns), although it
  copies every tuple twice: each partition is small enough for the caches.
- The paper also reports the peak at about 8 threads (Figure 12), on a different processor.
- Collection gets slower with more threads and more partitions (16 threads, 1'024 partitions: 8.8 ns per tuple).
  Construction does not. The cause is open and is the subject of the next experiment.

Deviations from the paper: the hash is computed again instead of stored in the tuple; a vector holds the small chunks
of a partition instead of a linked list; tuple counts follow from the chunk list. The paper states neither its chunk
sizes nor its partition count; here a small chunk is 4 KiB and a large chunk 2 MiB.

The concurrent code was also tested with ThreadSanitizer on the server (GCC 14): 17 tests passed, no report.
