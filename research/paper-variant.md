# The paper variant: the table exactly as Birler et al. describe it

Implemented 2026-12-14 as a separate variant beside the optimized table, so that both can be measured
against each other. It is the types `PaperUnchainedHashTable` and `PaperPartitionedBuildSide`, selected by the
policies `PaperBuildPolicy` and `PaperCollectionPolicy`. The optimized table keeps its defaults and is unchanged
in behaviour.

## What the paper variant does differently from the optimized table

| Part | Paper variant | Optimized table |
|---|---|---|
| Build hashes (Figure 10) | stored in a side array, read by both passes | computed again in each pass |
| Copy target | no prefetch | prefetched when it fits half the L2 cache (E026) |
| Collection chunks | 4 KiB small chunks | 16 KiB small chunks (E022) |
| Collection stores | ordinary stores only; the paper relies on its small chunks | non-temporal stores past the L3 share, from 4 workers on (E021, E028) |
| Probes | one key at a time, plus a pipelined batched probe | one key at a time |

Everything else is shared code and identical: layout, sentinel, directory packing, Bloom tags, hash functions,
slot count, counting sort, bump allocator and linked chunk lists.

## Labelled assumptions, because the paper states no value

- Hash seeds: the paper gives none, so both tables use the seeds from the digits of pi (`key_hash.h`).
- Chunk size: the paper shows small chunks that share a memory page but gives no size; 4 KiB is the page size.
- Partition count of a build from a tuple array: the paper describes a stream of unknown length; the benchmark
  builds from an array, so the 128 KiB partition heuristic of the optimized build is kept for both.
- Pipelined probes: the abstract names the technique and the paper shows no code for it. The batched probe here
  processes blocks of 64 keys in three stages (hash and prefetch directory, test filters and prefetch ranges,
  scan). That shape is this project's, not the paper's.

## Server measurement (`bench-server`, 2026-12-14)

Method: `paper_comparison_bench` in Release (`-O3 -march=native`), pinned to core 2, 720'720 tuples of 32 bytes,
4'194'304 probes, median of 5 repetitions; the two scalar columns and the build ran in the same process. Five
runs; the values below are the middle run of each column across runs and vary by about 3 %.

| Metric (ns) | Optimized | Paper | Paper, batched |
|---|---|---|---|
| Build per tuple | 9.09 | 9.39 | — |
| Probe, no match | 2.20 | 2.27 | 4.85 |
| Probe, 1 match | 9.97 | 10.04 | 12.74 |
| Probe, 8 matches | 11.39 | 11.33 | 15.06 |

Reading: the paper build costs about 3 % more than the optimized build, and its probes cost the same within
noise. The pipelined batched probe is slower on every workload here (2.2 times on the miss path). Likely causes,
not measured separately: the 8 MiB directory fits into the 32 MiB L3 cache, so the prefetches buy nothing; the
scalar loop already overlaps its independent iterations out of order; and the batched probe writes a zeroed
result array of 32 MiB per call for 4'194'304 keys. A batch over the whole input instead of 64-key blocks was
4.8 to 9.5 ns per probe, which is why the block form stays.

Correctness: 72 tests pass on the server (Debug, ASan/UBSan), including four tests that compare the paper
variant and the batched probe against the optimized table key by key.
