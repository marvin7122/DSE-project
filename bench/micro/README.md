# What `micro_bench.cpp` and `extension_bench.cpp` cover, and what stays on the benchmark server

`micro_bench.cpp` is the Google Benchmark suite that CodSpeed tracks on every push
to `main` and every pull request (`.github/workflows/codspeed.yml`, CPU simulation).
This file maps every performance question of the project to the cases that answer
it there, or to the server benchmark that answers it instead and why.

The simulation counts instructions and models the caches of one thread. It models
neither several threads, nor hardware prefetchers and memory-level parallelism, nor
streaming stores, huge pages or page faults. A question that needs one of those
stays on the benchmark server, under the A/B protocol of `research/PROTOCOL.md`;
everything else is a case below, so that a regression in it is visible on the pull
request that introduces it. All cases run on the paper's table size (720'720 tuples
of 32 bytes, Birler et al., Section 4) unless the case name says otherwise, and
every probe and join case checks its match total before it may report a time.

## Covered by CodSpeed

| Question | Cases |
|----------|-------|
| The probe KPIs of `kpi_bench` (filter path, branch, one and eight partners) | `probe_<table>/{miss,half,hit_m1,hit_m8}` for unchained, chained, Robin Hood, Swiss; `probe_unchained_batched/*` (instruction overhead only) |
| Single-threaded build KPIs | `build_<table>` for unchained, paper unchained, chained, Robin Hood, Swiss |
| Hash function cost (Figure 8) | `hash_64`, `hash_32` — overhead tripwires; in a real probe the hash hides under the cache miss |
| Probe cost against selectivity (Figure 5) | the KPIs at hit fractions 0, 0.5, 1 plus `probe_{unchained,chained}_selectivity/{sel_0_05,sel_0_10,sel_0_25}` |
| Probe cost against multiplicity (Figure 3) | the KPIs at 1 and 8 tuples per key plus `probe_{unchained,chained}_multiplicity/{m2,m4,m16}` |
| Table larger than the L3 cache (`*_large` KPIs) | `build_unchained_large`, `probe_unchained_large/{miss,hit}`, `probe_chained_large/hit` at 7'207'200 tuples |
| The real join operator, not only counting | `join_{unchained,chained,robin_hood}` with materialized output (plus `join_unchained_paper`), `semi_join_unchained/*`, `anti_join_unchained/half` |
| Skew and robustness (Zipf, heavy hitter) | `build_unchained_{zipf,heavy}`, `probe_{unchained,chained}_{zipf,heavy}` at Zipf exponent 0.99 and one key with 10 % of all tuples |
| Build input order (shuffled, sorted, grouped) | `build_unchained_{sorted,grouped}`, `build_chained_sorted`, `probe_{unchained,chained}_sorted` |
| Build tuple width (Section 3.4, copying vs linking) | `build_unchained_tuple{16,64,128,256}`, `probe_unchained_tuple{16,64,128,256}` (32 bytes is the paper case above) |
| 32-bit join keys | `build_unchained_narrow`, `probe_unchained_narrow/{miss,hit}` at the same sizes as the 64-bit cases |
| The tables that the DuckDB extension uses (`extension_bench.cpp`): tuple blocks, bucket table, dense key table, unchained table with duplicate keys, packed values | `collect_*`, `build_{bucket,dense,unchained}_{narrow,wide}`, `probe_{bucket,dense,dense_duplicates,unchained_duplicates}_{narrow,wide}`, `pack_values`, `unpack_values`, inside and outside of the L2 cache |
| Competitors (Sections 3.4 and 4) | every `*_chained`, `*_robin_hood`, `*_swiss` and `*_unchained_paper` case: the same workloads on the competitor tables, so the unchained numbers are never read without their reference |

Two cases must not be read at face value in the simulation:

- `probe_unchained_batched/*` exists to create memory-level parallelism on real
  hardware. The serial simulation cannot credit that; it prices the bookkeeping.
  A slower simulated batched probe can still be the faster one on the server.
- `probe_chained_zipf` uses only 4'096 of the 65'536 shuffled probe keys: a full
  iteration follows so many long chains that it takes 18 s on hardware and minutes
  in the simulation. The prefix follows the same distribution.

## Stays on the benchmark server

| Question | Where | Why not in the simulation |
|----------|-------|---------------------------|
| Parallel build and join, build throughput by thread count (Figure 12, five KPIs) | `kpi_bench` (`build_parallel*`), `build_throughput_bench`, `parallel_join_bench`, `partitioned_join_bench` | the simulation runs one thread at a time |
| Fresh vs reused allocation, page faults, huge pages (Section 3.5) | `kpi_bench` (`build_fresh_*`, `build_reused_*`), `placed_build_bench` | no page faults, no huge pages, no kernel in the model |
| Batched probing and prefetching as a hardware effect | `batched_probe_bench`, the A/B experiments 050/051 | no prefetchers, no memory-level parallelism in the model |
| Streaming stores in the build | the A/B experiments on `streaming_store.h` | not modeled |
| Full sweeps for the report's plots (all multiplicities 1–16, selectivity in steps of 0.1, tuple sizes × thread counts, …) | `probe_multiplicity_bench`, `probe_selectivity_bench`, `tuple_size_bench`, `paper_comparison_bench`, `skew_bench` | CodSpeed tracks representative points of each curve; a plot needs the whole sweep at wall-clock precision |
| End-to-end workloads (TPC-H replay, the DuckDB extension, storage choice) | `tpch_replay_bench`, `duckdb_extension/`, `storage_choice_bench` | a whole system around the table; the simulation prices the operator, the server prices the system |
| Filter false-positive rates | `filter_false_positive_bench`, `filter_false_positive_model_bench` | a count, not a time; its cost already shows in the `miss` probe cases |
| Several key columns, aggregation, text values, scan filters (experiments 073–098) | the DuckDB-extension benchmarks and experiments named there | these paths need DuckDB, which this suite does not link |

## Reading the two together

CodSpeed is the per-commit tripwire: deterministic instruction counts, so a change
that makes a tracked path do more work is caught on its pull request. The server is
the judge: no optimization is kept or rejected by a CodSpeed number alone, only by
the A/B protocol on the KPIs. A flat CodSpeed report on a change to a server-only
path (parallel build, huge pages, the extension) means "no signal", not "no effect".
