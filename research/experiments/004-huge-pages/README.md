# E004: huge pages for the directory and the tuples

Hypothesis: every KPI that reaches beyond the filter gets faster, probes with matches by 10 % or more;
`build_fresh_ns_per_tuple` drops most, because 31 MB need 16 page faults instead of about 7'700.

Mechanism: the directory (8 MB) and the tuples (23 MB) span about 7'700 pages of 4 KiB. The Zen 4 data TLB holds 72
entries at level 1 and 3'072 at level 2, so random probes miss it. On the server, `perf stat` counted a miss for 41 %
of the data TLB accesses of `kpi_bench` at E002. With 2 MiB pages, 16 entries cover the whole table.

Change: `UninitializedArray` aligns arrays of at least 2 MiB to 2 MiB and calls `madvise(MADV_HUGEPAGE)`; the directory
now uses this array as well. Cost: up to 2 MiB of unused memory per array.

Source: Birler et al., DaMoN 2024, Section 3.3.1 (huge pages against TLB misses); madvise(2).

Result: kept. Every KPI is better (`ab.csv`): probe_hit_m8 -50 %, probe_hit_m1 -29 %, probe_half -20 %, probe_miss
-9 %, build_fresh -33 %, build_reused -6 %.

The chained table does not use this array. A comparison of the two tables must give both the same page size, for example
with `GLIBC_TUNABLES=glibc.malloc.hugetlb=1`.
