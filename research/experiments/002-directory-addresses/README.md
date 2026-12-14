# E002: store tuple addresses in the directory

Status: measured on a laptop only. The protocol (`research/PROTOCOL.md`, branch `autoresearch`) requires a run on the
benchmark server, so this result is preliminary and the commit is not marked `perf`.

Hypothesis: probes that read the tuple range get faster; probes that the Bloom filter rejects stay the same.

Mechanism: a position must be turned into an address (load the start of the tuple array, multiply by 32, add) for both
ends of the range. A stored address needs none of these steps.

Change: a directory entry holds the end address of its tuple range instead of a position in the tuple array.

Source: Birler et al., DaMoN 2024, Sections 3.1 and 3.3.3, Figure 4 (lines 12 and 13) and Figure 10.

## Setup

720'720 tuples of 32 bytes (the paper's size), one thread, 5 alternating rounds, reproducible with `compare.sh`. The
machine has an 8 MiB L3 cache and ran with the `powersave` governor (`environment-*.txt`). The paper used a Ryzen 9
5950X, so absolute times are not comparable with the paper.

## Result

Unchained table, median over the rounds with the range in brackets. Verdict by the protocol's rule: "better" = median
at least 2 % lower and the slowest new run below the old median.

| Case | ns per probe before | ns per probe after | Instructions before | after | Verdict |
|------|---------------------|--------------------|---------------------|-------|---------|
| No probe hits             | 13.7 [13.4, 14.3]    | 13.2 [13.0, 14.0]    | 28.3  | 29.2  | same |
| Half of the probes hit    | 40.5 [40.2, 42.3]    | 37.9 [36.8, 41.3]    | 45.0  | 42.0  | same |
| Every probe hits          | 55.2 [53.9, 61.8]    | 49.0 [47.9, 50.5]    | 61.8  | 54.8  | better |
| No probe hits, filter off | 39.1 [38.5, 39.8]    | 33.8 [33.2, 36.1]    | 47.3  | 39.8  | better |
| 4 tuples per key          | 77.7 [75.6, 82.6]    | 71.1 [68.8, 73.5]    | 82.9  | 75.9  | better |
| 8 tuples per key          | 103.4 [100.2, 110.6] | 101.0 [98.3, 102.1]  | 110.6 | 103.6 | better |
| 16 tuples per key         | 139.9 [135.7, 153.3] | 142.1 [138.5, 156.7] | 162.8 | 155.9 | same |

- The saving is a constant 7 instructions per matching probe, so the cost of the scan hides it at 16 tuples per key.
- Rejected probes need one instruction more. This was not expected, and the cause has not been investigated.
- Build time per tuple: same.

Cost: the table can no longer be copied, and the code needs one integer-to-pointer conversion.

Decision: kept, because it speeds up matching probes and follows the paper's layout. Confirm on the server.
