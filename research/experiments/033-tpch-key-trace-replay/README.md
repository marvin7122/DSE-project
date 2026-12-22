# E033: TPC-H-derived key trace replay

Status: answered (2026-12-22); the result is at the end, everything else was written before the measurement. A result from this harness is a "TPC-H-derived key trace" result: real TPC-H key
columns replayed through this project's three hash tables. It is not a TPC-H result, not a TPC-H benchmark run,
and must never be reported as one: no TPC-H query is executed, only the join keys of two columns are replayed,
without the remaining columns, operators, or the TPC-H rules.

## Hypothesis

Every workload so far generates its keys with `get_distinct_key` (`src/workload.cpp`): the SplitMix64 finalizer
of a key index. Two properties of real join keys are therefore untested by construction.

1. Probe order. A real probe side is a table scan, and its key order is clustered: in `lineitem`, the rows of
   one order are stored together, so many consecutive probe keys are equal (`l_orderkey`) or near each other.
   The synthetic probes are shuffled uniformly at random. Consecutive equal probes hit the same directory slot
   and the same tuple range while both are still in the cache, and the filter branch outcome repeats; random
   probes pay a new slot and an unpredictable branch almost every time. The probe cost measured on shuffled
   keys can therefore overstate the cost on a clustered scan order, and the ranking of the three tables can
   change, because the chained table re-follows a chain that is still cached while the unchained table
   re-scans a range that is still cached.
2. Key values. TPC-H keys are small sequential integers (1, 2, 3, ... with the gaps that `dbgen` leaves).
   SplitMix-scrambled keys cannot test the high-bit quality of the paper's `hash64` (`src/key_hash.h`): the
   slot of the unchained table is selected by the highest hash bits, so a hash that spreads sequential
   integers unevenly over its high bits produces overloaded and empty slots, longer slot scans, and a higher
   Bloom filter false-positive rate, while scrambled input hides the defect by pre-mixing the keys.
   `hash64` is two CRC32 digests and one multiplication (Birler et al., Figure 8); a CRC is linear, and the
   dense-key weakness that E014 measured for `hash32` (59 % more filter false positives on dense keys than
   with `hash64`) is the reason to expect non-uniform slot occupancy on sequential integers to be observable
   at all. The slot-occupancy maximum and mean that the replay bench prints for the unchained table make the
   occupancy observable without a table change.

Expectations, written before the measurement:

1. On the `orders`/`lineitem` trace at a comparable table size, the nanoseconds per probe of every table are
   lower than on the shuffled synthetic probes with a similar hit rate, because consecutive `l_orderkey`
   probes repeat the previous slot.
2. The unchained table's slot-occupancy maximum on sequential build keys is clearly above the mean (more than
   the Poisson spread of the synthetic keys at the same load), if `hash64` mixes small integers unevenly into
   its high bits; a maximum close to the synthetic one refutes the hash-quality concern for these columns.
3. All three tables report the same match count on every trace, and the count equals the `COUNT(*)` of the
   corresponding SQL join (the bench exits 1 otherwise).

## Traces

Each trace is a pair of files of raw little-endian `uint64_t` keys, one key per row, in the row order of the
source table: a build file and a probe file. `tools/dump_tpch_keys.sql` produces them with DuckDB after
`CALL dbgen(sf = ...)` from DuckDB's `tpch` extension, and prints the expected match count of each pair as a
SQL join count. `bench/tpch_replay_bench.cpp` replays one pair: it loads both files without timing, builds
payloads as row numbers with the key bits unchanged (never `get_distinct_key`), builds all three tables, and
measures the probe side with the same helper as `probe_selectivity_bench`.

| Trace | Build keys | Probe keys | What it tests |
|-------|------------|------------|---------------|
| `orders_lineitem` | `orders.o_orderkey` (all rows) | `lineitem.l_orderkey` (all rows) | clustered probe order, about 4 matches per build key, every probe hits |
| `customer_orders` | `customer.c_custkey` (all rows) | `orders.o_custkey` (all rows) | about 10 probe rows per build key, scattered custkey order, every probe hits |
| `part_lineitem` | `part.p_partkey` (all rows) | `lineitem.l_partkey` (all rows) | large probe side over a small build side, every probe hits |
| `orders_selective_lineitem` | `orders.o_orderkey` where `o_orderdate < DATE '1995-03-15'` | `lineitem.l_orderkey` (all rows) | the selective variant, in the shape of TPC-H Q3's build-side filter: roughly half of the probes miss, and the misses are clustered by order, so the Bloom filter and its branch see runs of misses instead of shuffled ones |

Method for the later measurement: generate one scale factor (SF1 gives 1'500'000 `orders` rows and about
6'000'000 `lineitem` rows; a smaller factor for a smoke run), replay every trace with the release binary on
the benchmark server inside a reserved slot, and compare against `probe_selectivity_bench` at the nearest
tuple and probe counts. Key files stay outside the repository (an SF1 probe file is about 48 MB); the SQL
script plus the scale factor and the DuckDB version reproduce them.

Source of the columns: the TPC-H schema as generated by `dbgen` (TPC-H specification, Section 1; DuckDB's
`tpch` extension wraps the same generator). Source of the selective variant's date: the build-side filter of
TPC-H Q3 (`o_orderdate < date '1995-03-15'`), used here only as a date that splits `orders` into two halves
of known size; the rest of Q3 is not executed.

## Result (server, scale factor 1, medians of 3 runs, `raw/`)

Code state: before E037. Nanoseconds per probe:

| Trace | Chained | Unchained | Robin Hood |
|---|---|---|---|
| customer_orders | 8.75 | 6.40 | 8.98 |
| orders_lineitem | 13.88 | 13.24 | 17.75 |
| orders_selective_lineitem | 5.93 | 5.02 | 11.08 |
| part_lineitem | 10.44 | 7.51 | 6.51 |

- The unchained table is 5 to 28 % faster than the chained table. That is a much smaller lead than with the shuffled
  synthetic keys (one match per probe, 720'720 tuples, E030: 9.1 against 18.9 ns).
- Robin Hood is the fastest table on `part_lineitem`. The cause was not examined.
- Expectation 1 was not tested directly: no shuffled workload with the table sizes of the traces was measured.
- Expectation 2 is refuted: the fullest slot holds 6 to 8 tuples at a mean of 0.57 to 0.76, so `hash64` spreads the
  sequential keys without overloaded slots.
- Expectation 3 holds: every match count equals the SQL join count.
