# E022: small chunks of 16 KiB instead of 4 KiB

Change: `kSmallChunkBytes` of the tuple collection from 4 KiB to 16 KiB, the better candidate of the sweep in E016.

Why it may help: a partition receives memory four times less often, and its tuples lie in longer contiguous pieces, which
suits the hardware prefetcher when the construction reads them twice.

Source: Birler et al., Section 3.3.1 (small chunks per partition; the paper does not state their size).

Expectations from the sweep: `build_fresh` -8 %, `build_reused` -5 %. Risk: `build_parallel8` was 3.9 % slower, just below
the limit. With 256 partitions, one worker then holds at least 4 MiB of chunks, its whole share of the L3 cache (E021),
so it may start streaming although its tuples would fit.

Fixed before the measurement: if the rule calls any KPI worse, 16 KiB is rejected, and 8 KiB, the only other candidate,
gets one A/B comparison of its own (E023). No further sizes are tried.

## Result: kept

`ab.csv`, 9 rounds: `build_fresh` -8.3 %, `build_reused` -5.0 %, all others "same". The sweep predicted both values.

Costs:

- `build_parallel8` is 3.7 % slower. That is below the threshold of 4 %, but the sweep showed 3.9 %, so the slowdown is
  real. `build_parallel16` (-3.6 %) and `build_parallel8_large` (-3.4 %) changed by as much in the other direction.
- Every worker reserves at least one chunk per partition that it has a tuple for: with 8 workers and 256 partitions 32 MiB
  instead of 8 MiB, more than the 23 MB of tuples of the paper's build side.

Possible cause of the slowdown, not tested: a worker switches to streaming stores by the memory of its chunks, not by its
tuples (E021). With 720'720 tuples and 8 workers it holds 2.9 MB of tuples, but at least 4 MiB of chunks, its whole share
of the cache. Backlog item E023. (The README above reserved that number for chunks of 8 KiB, which are not needed now.)
