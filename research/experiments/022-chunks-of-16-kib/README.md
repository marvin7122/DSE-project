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
