# Figures 3, 5 and 7 after E004

Code state: after E004 (`environment.txt` holds the fingerprint). All allocations of both tables use transparent huge
pages through `GLIBC_TUNABLES=glibc.malloc.hugetlb=1`, so the page size does not favour one table.
`figure3_multiplicity_chained_4k_pages.csv` is the same run without that setting: there, only the unchained table has
huge pages. The build columns are single runs and are not used.

To reproduce: run the four figure benchmarks of `build/release/bench/` with this setting under `taskset -c 2`.
