# E000: baseline

State: single-threaded counting-sort build, directory entries with 48-bit tuple positions and a 16-bit Bloom filter,
the paper's hash and tag table, 720'720 tuples of 32 bytes. This is the state before E002.

- `aa/`: `kpi_bench` against itself. Every KPI differs by less than 2 %, so the decision rule exceeds the noise.
- `figure3_multiplicity.csv`, `figure5_selectivity.csv`, `figure7_*.csv`: the figure benchmarks of the paper. Their
  build columns are single runs that mix fresh and reused memory; only the KPIs separate the two.
