# E013: Robin Hood open addressing, the second competitor

Change: a join hash table with open addressing and Robin Hood insertion (`src/robin_hood_hash_table.h`), and its rows in
the benchmarks of Figures 3 and 5. Birler et al. compare against such a table in Figure 16 (TPC-H inside Umbra) and
report that it is on average half as fast as the chained and the unchained table.

The paper does not describe its Robin Hood table. These are assumptions of this project, not facts from the paper:

- linear probing, and the slots hold the tuples themselves (Section 3.1: "store all tuples in a single contiguous array");
- the same `hash64` as the other tables, with the high bits as the home slot;
- at most 75 % of the slots are used, the slot count is a power of two;
- every slot stores its probe length, so that a probe without a match stops early; there is no Bloom filter;
- the build uses one thread.

Source of the insertion rule: Celis, Larson, Munro, "Robin Hood Hashing", FOCS 1985.

Expectations, written before the measurement (720'720 tuples):

1. Selectivity 0: slower than the unchained table, because a probe has to read a slot of 40 bytes from a 40 MiB array
   where the filter needs one entry of an 8 MiB directory.
2. Selectivity 1 without duplicates: about as fast as the unchained table, which needs two dependent reads.
3. 16 tuples per key: clearly slower than the unchained table, because duplicates push other keys away from their home
   slots.
4. The KPIs of the unchained table stay the same, because its code does not change.

## Result

Medians of three runs (`figure3_multiplicity_run*.csv`, `figure5_selectivity_run*.csv`), in ns per probe:

| Workload                         | Chained | Unchained | Robin Hood |
|----------------------------------|---------|-----------|------------|
| Selectivity 0, 1 tuple per key   | 2.8     | 2.3       | 20.0       |
| Selectivity 0.5, 1 tuple per key | 15.9    | 9.7       | 21.3       |
| Selectivity 1, 1 tuple per key   | 18.9    | 10.2      | 21.6       |
| Selectivity 1, 4 tuples per key  | 27.4    | 9.1       | 40.7       |
| Selectivity 1, 16 tuples per key | 75.4    | 18.3      | 67.4       |

Single-threaded build (single runs, not medians): 24.5 ns per tuple without duplicates and 61.3 ns with 16 tuples per
key, against 10.7 and 9.7 ns for the unchained table.

1. Confirmed: without matches the Robin Hood table takes 9 times as long as the unchained table.
2. Refuted: without duplicates it takes twice as long, not about the same time. A probe cannot stop at the first match,
   because duplicates may follow, so it walks on to the first tuple that is closer to its home slot. The counters show
   5.7 instead of 3.0 L1 misses and 1.05 instead of 0.71 mispredicted branches per probe.
3. Confirmed: with 16 tuples per key it takes 3.7 times as long as the unchained table. It is faster than the chained
   table there, because it reads the duplicates from adjacent slots.
4. The code of the unchained table is unchanged, and both `kpi_bench` binaries are byte-identical
   (`fingerprints.txt`). Nevertheless the decision rule reports `probe_hit_m1_ns` as 3.7 % better (`ab.csv`). That is a
   false positive of the rule; see experiment 018.

The factor of 2 in the paper is the average over whole TPC-H queries in Umbra, so it must not be compared with the factors
above.
