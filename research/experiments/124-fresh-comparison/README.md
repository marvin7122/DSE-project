# E124: the current extension against DuckDB, query by query, and its profile (diagnosis, no source change)

## Question

How fast is the current extension against plain DuckDB, query by query, and where does its remaining time go? E115,
E116, E120 and E122 were kept after the last comparison (E112: TPC-H SF 10 0.712 with 1 thread and 0.722 with 16, the
ten shapes 0.422 and 0.596, query 20 at 1.02).

## Method (written before anything is measured)

- Source: `main` with the accepted source of E122. One Release binary, `packed10`; `packed10-control` is a copy.
  All comparisons with DuckDB (`compare_joins.sh`: Release, ASan with UBSan, TSan) run first; a failure stops.
- DuckDB and ours are the same binary: a wrapper named `duckdb` turns `unchained_join` and `unchained_aggregate` off in
  the statements of `research/run_gate.sh`; ours has both on.
- 22 TPC-H queries (SF 10) and the ten shapes, 1 and 16 threads (16 pinned). `run_gate.sh` in mode `each` starts
  `duckdb`, `packed10` and `packed10-control` next to each other in every round, in rotating and reversing order; one
  cold and 2 (1 thread) or 10 (16 threads) counted executions per start. At least 20 rounds.
- Per query: ours / DuckDB as the 20 % trimmed mean of the paired ratios of the rounds with its 95 % bootstrap
  interval (`bench/query_gate.cpp`), time only. The half width must be at most 2 % (1 thread) or 3 % (16), written as
  limits of 4 % and 6 % in the plan. A query that misses this is measured afresh with `packed10` alone and more rounds
  (`query_gate more`, depending on the width only), and that run replaces its data. The copy shows the noise.
- Totals: the median over the rounds of the ratio of the summed query times (`query_gate summary`).
- Peak memory: largest resident set of one process per query, `duckdb` and ours, 3 runs.
- Profile of ours only, 16 threads and 1 thread, sampled as in E112 (cycles, DRAM fills, TLB misses; its
  `analyze_profile.py` and `classify.py`).
- Then at most five ideas from the profile, each with the measured time of the affected code.
- Every build and measurement holds the shared build lock for one build or one round and checks for a quiet machine.

## Results

| Ours / DuckDB (E112) | 1 thread | 16 threads |
|---|---|---|
| TPC-H total | 0.706 (0.712) | 0.757 (0.722) |
| Ten shapes total | 0.407 (0.422) | 0.565 (0.596) |

E112 ran all executions of a binary in one process, unpinned, in 3 rounds; here every start is its own process and 16
threads are pinned. The differences to E112 therefore do not show what E115 to E122 gained or lost.

- No query is slower than DuckDB with 1 thread. Less than 3 % faster: queries 1, 6, 11, 12 and 19 (0.980 to 1.000).
- With 16 threads queries 1, 12, 17 and 19 are at 1.007 to 1.015, query 6 at 0.985; all five intervals include 1.
- Query 18: 0.239 and 0.444. Query 20: 0.785 and 0.846 (E112: 1.02 with 1 thread).
- Peak memory: the median ratio is 0.99. Above DuckDB: `sparse_three_columns` +216 and +243 MiB (1.21 and 1.24),
  query 21 +95 and +100 MiB (1.11 and 1.12), `sparse_duplicates` with 16 threads 1.08, query 4 1.03 to 1.04.
- Correctness: 498 comparisons each in Release, under ASan with UBSan and under TSan, no failure; the TSan control
  (a lock removed) was reported 41 times (`raw/checks.log`).
- 25 starts were discarded as disturbed in the main run (`raw/main/discarded.csv`).
- Seven queries with 16 threads had too wide an interval after 20 rounds (1, 4, 6, 7, 11, 12, 17). They were measured
  again as written above; their ratios, intervals and rounds are from that run
  (`raw/judge-more.txt`), their times in ms and the totals from the main run.
- The copy `packed10-control` gives the same totals within 0.004 (`raw/judge-packed10-control.txt`). The bootstrap
  interval of a single query is narrower than the difference between the two copies in places (query 19, 1 thread:
  0.999 and 1.010), so differences of about 1 % (1 thread) and 3 % (16) are not resolved.

Times are medians of the starts in microseconds, shown in ms; memory is the median of 3 runs.

### 1 thread

| Query | DuckDB ms | Ours ms | Ours / DuckDB (95 %) | Rounds | Peak MiB DuckDB / ours |
|---|---|---|---|---|---|
| tpch1 | 616 | 615 | 0.999 (0.996 to 1.003) | 20 | 616 / 616 |
| tpch2 | 39 | 35 | 0.905 (0.903 to 0.908) | 20 | 128 / 119 |
| tpch3 | 330 | 261 | 0.793 (0.791 to 0.794) | 20 | 777 / 740 |
| tpch4 | 288 | 278 | 0.963 (0.958 to 0.967) | 20 | 536 / 553 |
| tpch5 | 337 | 279 | 0.828 (0.826 to 0.831) | 20 | 780 / 801 |
| tpch6 | 170 | 170 | 1.000 (0.997 to 1.003) | 20 | 600 / 600 |
| tpch7 | 344 | 322 | 0.935 (0.932 to 0.937) | 20 | 961 / 946 |
| tpch8 | 316 | 283 | 0.895 (0.892 to 0.898) | 20 | 999 / 999 |
| tpch9 | 1536 | 651 | 0.423 (0.421 to 0.425) | 20 | 1608 / 1237 |
| tpch10 | 672 | 605 | 0.900 (0.896 to 0.903) | 20 | 1022 / 1028 |
| tpch11 | 52 | 51 | 0.980 (0.976 to 0.984) | 20 | 127 / 127 |
| tpch12 | 356 | 350 | 0.984 (0.981 to 0.987) | 20 | 639 / 637 |
| tpch13 | 1093 | 806 | 0.736 (0.735 to 0.738) | 20 | 509 / 426 |
| tpch14 | 307 | 263 | 0.856 (0.852 to 0.859) | 20 | 845 / 805 |
| tpch15 | 192 | 178 | 0.930 (0.927 to 0.933) | 20 | 661 / 661 |
| tpch16 | 195 | 171 | 0.875 (0.873 to 0.877) | 20 | 227 / 217 |
| tpch17 | 315 | 303 | 0.964 (0.958 to 0.969) | 20 | 659 / 659 |
| tpch18 | 1762 | 421 | 0.239 (0.237 to 0.240) | 20 | 1338 / 943 |
| tpch19 | 263 | 264 | 0.999 (0.989 to 1.006) | 20 | 947 / 947 |
| tpch20 | 357 | 280 | 0.785 (0.783 to 0.786) | 20 | 827 / 825 |
| tpch21 | 881 | 730 | 0.832 (0.826 to 0.837) | 20 | 829 / 924 |
| tpch22 | 214 | 194 | 0.903 (0.901 to 0.905) | 20 | 215 / 211 |
| dense_duplicates | 722 | 272 | 0.377 (0.375 to 0.379) | 20 | 338 / 184 |
| dense_orders_three_columns | 1907 | 451 | 0.235 (0.233 to 0.237) | 20 | 1278 / 667 |
| dense_skewed | 665 | 236 | 0.355 (0.353 to 0.356) | 20 | 339 / 184 |
| dense_three_columns | 2799 | 1230 | 0.439 (0.438 to 0.440) | 20 | 669 / 621 |
| sparse_duplicates | 734 | 375 | 0.510 (0.508 to 0.512) | 20 | 361 / 364 |
| sparse_one_column | 1499 | 504 | 0.337 (0.335 to 0.338) | 20 | 843 / 780 |
| sparse_one_null | 1496 | 514 | 0.344 (0.342 to 0.345) | 20 | 842 / 781 |
| sparse_ten_percent_match | 1225 | 351 | 0.286 (0.285 to 0.287) | 20 | 812 / 780 |
| sparse_text | 1813 | 981 | 0.538 (0.531 to 0.545) | 20 | 1135 / 1143 |
| sparse_three_columns | 1820 | 1078 | 0.593 (0.589 to 0.596) | 20 | 1017 / 1233 |
| **TPC-H total** | 10635 | 7514 | **0.706** (copy 0.706) | 20 | |
| **Shapes total** | 14691 | 5991 | **0.407** (copy 0.407) | 20 | |

### 16 threads

| Query | DuckDB ms | Ours ms | Ours / DuckDB (95 %) | Rounds | Peak MiB DuckDB / ours |
|---|---|---|---|---|---|
| tpch1 | 46 | 45 | 1.014 (0.994 to 1.037) | 31 | 623 / 623 |
| tpch2 | 12 | 11 | 0.939 (0.910 to 0.968) | 20 | 147 / 140 |
| tpch3 | 48 | 38 | 0.787 (0.762 to 0.814) | 20 | 814 / 780 |
| tpch4 | 44 | 34 | 0.775 (0.744 to 0.803) | 20 | 544 / 567 |
| tpch5 | 46 | 36 | 0.774 (0.741 to 0.799) | 20 | 802 / 825 |
| tpch6 | 14 | 14 | 0.985 (0.965 to 1.007) | 105 | 605 / 604 |
| tpch7 | 44 | 41 | 0.943 (0.914 to 0.969) | 20 | 1000 / 982 |
| tpch8 | 43 | 37 | 0.855 (0.831 to 0.882) | 20 | 1027 / 1014 |
| tpch9 | 167 | 83 | 0.495 (0.491 to 0.497) | 20 | 1626 / 1267 |
| tpch10 | 97 | 77 | 0.797 (0.782 to 0.807) | 20 | 1139 / 1161 |
| tpch11 | 8 | 8 | 0.958 (0.940 to 0.976) | 141 | 152 / 150 |
| tpch12 | 36 | 37 | 1.007 (0.984 to 1.029) | 65 | 662 / 662 |
| tpch13 | 118 | 86 | 0.735 (0.728 to 0.744) | 20 | 805 / 435 |
| tpch14 | 36 | 30 | 0.820 (0.812 to 0.833) | 20 | 863 / 829 |
| tpch15 | 24 | 19 | 0.793 (0.779 to 0.808) | 20 | 763 / 663 |
| tpch16 | 48 | 43 | 0.888 (0.875 to 0.899) | 20 | 344 / 340 |
| tpch17 | 31 | 32 | 1.013 (0.988 to 1.035) | 55 | 678 / 680 |
| tpch18 | 145 | 65 | 0.444 (0.434 to 0.451) | 20 | 1122 / 957 |
| tpch19 | 26 | 27 | 1.015 (0.992 to 1.042) | 20 | 959 / 959 |
| tpch20 | 36 | 31 | 0.846 (0.825 to 0.869) | 20 | 861 / 850 |
| tpch21 | 88 | 83 | 0.926 (0.899 to 0.956) | 20 | 850 / 950 |
| tpch22 | 32 | 29 | 0.903 (0.875 to 0.934) | 20 | 231 / 231 |
| dense_duplicates | 91 | 43 | 0.474 (0.465 to 0.482) | 20 | 349 / 206 |
| dense_orders_three_columns | 197 | 60 | 0.307 (0.304 to 0.310) | 20 | 1282 / 684 |
| dense_skewed | 79 | 42 | 0.520 (0.511 to 0.533) | 20 | 349 / 207 |
| dense_three_columns | 226 | 124 | 0.548 (0.547 to 0.550) | 20 | 676 / 638 |
| sparse_duplicates | 94 | 66 | 0.704 (0.697 to 0.717) | 20 | 369 / 399 |
| sparse_one_column | 159 | 85 | 0.535 (0.532 to 0.540) | 20 | 846 / 797 |
| sparse_one_null | 160 | 88 | 0.548 (0.545 to 0.551) | 20 | 846 / 798 |
| sparse_ten_percent_match | 146 | 68 | 0.465 (0.463 to 0.467) | 20 | 814 / 798 |
| sparse_text | 195 | 154 | 0.789 (0.786 to 0.792) | 20 | 1145 / 1164 |
| sparse_three_columns | 193 | 140 | 0.723 (0.719 to 0.728) | 20 | 1023 / 1266 |
| **TPC-H total** | 1195 | 912 | **0.757** (copy 0.753) | 20 | |
| **Shapes total** | 1542 | 871 | **0.565** (copy 0.566) | 20 | |

## Profile of ours (`raw/profile.txt`, `raw/profile.sh`)

Classes are assigned by function name, so they are approximate. "Other" holds strings, comparisons, filters of the
scans and copies.

| TPC-H, share of cycles | 16 threads | 1 thread | E112, 16 threads |
|---|---|---|---|
| Scan and decompression | 26.2 % | 28.8 % | 25.1 % |
| Kernel (mostly reading the file) | 15.2 % | 11.0 % | 14.2 % |
| Our joins and aggregation | 12.0 % | 9.2 % | 15.0 % |
| Filters that joins send to the scans (DuckDB's code) | 7.3 % | 8.9 % | 6.0 % |
| DuckDB's row format and hashing | 3.0 % | 2.2 % | 3.0 % |
| DuckDB's aggregation | 2.1 % | 2.5 % | 2.9 % |
| DuckDB's joins | 1.1 % | 1.1 % | 1.0 % |
| Other | 33.1 % | 36.3 % | 32.7 % |

Ours by phase, % of all cycles (16 / 1 thread): dense aggregation 6.5 / 4.5, probe 2.5 / 2.5, collect 1.5 / 1.2,
build 1.2 / 0.7.

Share of each query's cycles in our functions, % (16 / 1 thread):

| Query | Share | Query | Share |
|---|---|---|---|
| 18 | 57 / 64 | 7 | 5 / 5 |
| 21 | 26 / 24 | 10 | 3 / 2 |
| 9 | 21 / 12 | 4 | 4 / 4 |
| 13 | 19 / 10 | 14 | 3 / 4 |
| 15 | 14 / 5 | 22 | 3 / 3 |
| 3 | 6 / 6 | 2 | 0 / 9 |
| 5 | 6 / 5 | 1, 6, 8, 11, 12, 16, 17, 19, 20 | at most 2 (8: 2 / 2) |

The ten largest functions of ours, % of all TPC-H cycles:

| Function | 16 threads | 1 thread | Queries |
|---|---|---|---|
| `PhysicalDenseAggregate::Sink` | 4.32 | 2.29 | 18, 13, 15 |
| `PhysicalDenseAggregate::GetDataInternal` | 1.20 | 0.99 | 18, 13 |
| `visit_matches` of the right semi and anti join | 1.02 | 0.97 | 21 |
| `find_runs` (dense aggregation) | 0.98 | 1.18 | 18, 13, 15 |
| `PackedKeys::add_column` | 0.70 | 0.68 | 21, 9, 5 |
| `BasicDenseKeyTable::place_unique_values` | 0.60 | 0.20 | 9, 10, 16 |
| `PhysicalUnchainedJoin::ExecuteInternal` | 0.52 | 0.42 | 9, 10, 21 |
| `PhysicalUnchainedJoin::Sink` | 0.49 | 0.22 | 9, 7, 14 |
| `PhysicalRightJoin::ExecuteInternal` | 0.26 | 0.30 | 21 |
| `BasicDenseKeyTable::mark_present_keys` | 0.25 | 0.17 | 9, 10, 7 |

Shapes, 1 thread: the lookup in the bucket table is 55 to 63 % of the cycles of the sparse shapes with unique keys
(35 % with a text),
`list_matches` 45 to 64 % of the duplicate shapes, and, with 16 threads,
the gathers from DuckDB's row format are 58 % of
`dense_three_columns` (idea 70, still open).

## Ideas

Two, both small. Their bounds are the time of the affected code; neither was measured with a change: the throwaways
(`raw/throwaway-*.patch`, `raw/bound.sh`) were stopped during their build, before any timing, because another
measurement had priority.

**A (new, idea 73). Read a single key column without copying it into `PackedKeys`.** A join with one key column
clears two buffers and writes keys and match masks per chunk before the probe; the right join then copies them again
into its probe tuples.
- Affected: `add_column` 0.70 / 0.68 % of TPC-H cycles (16 / 1 thread), 7 / 6 % of query 21, about 1 % of queries 9
  and 5; `PhysicalRightJoin::ExecuteInternal` 0.26 / 0.30 %, 3 % of query 21. At most about 10 % of query 21.
- Proof: the right semi and anti joins of query 21 have one equality, `l_orderkey`; `l_suppkey IS DISTINCT FROM` is
  the second condition. Composite keys (query 9's join with `partsupp`) do not profit.
- Effort low. Chance medium: the first read of the column from memory stays, so the gain is well below the bound.

**B (idea 62, reason for rejection no longer holds). Additions without `lock` in the dense aggregation if one thread
fills it.** E099 dropped it with 3.1 % on query 18 with 16 threads, below the 5 % asked for and within the noise then.
Now any resolved gain counts, 2 % is resolved, and 1 thread was never measured.
- Affected: `Sink` 2.29 % of TPC-H cycles with 1 thread; 27 % of query 18, 8 % of query 13, 4 % of query 15. Only the
  locked instructions of it can be saved.
- Effort low. Chance medium. Applies only where one thread fills the aggregation.

No new idea comes from the rest: scans, kernel and DuckDB's filter loop (5.5 to 7.3 % of TPC-H, idea 71) are not ours
or were tested; the string search of query 13 is DuckDB's expression.

## Not done

- The bounds of A and B by throwaway.
