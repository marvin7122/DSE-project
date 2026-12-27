# E097: key and build values share 128 bits

Status: stopped after the count, not implemented, nothing measured. No join of the ten shapes or of TPC-H can get a smaller tuple.

## Question

E096 packs build values into the payload word if they need at most 64 bits. `sparse_three_columns` keeps its tuple of 32 bytes, because its values need 74 bits
(23, 25 and 26). If the key needs far fewer than 64 bits, can the values that do not fit into the payload word use the upper bits of the key word, so that the
tuple takes 16 bytes?

## Bound

A shared tuple needs key bits plus value bits of at most 128.

**The shape.** The keys of `sparse_three_columns` are `(hash(i) >> 1)::BIGINT`. In `db/shapes.duckdb` the build keys lie between 0 and 9,223,371,035,009,373,910, so a
key needs 63 bits. 63 + 74 = 137 bits, 9 too many. Keys from a hash have no spare bits, and the column statistics cannot change that.

**TPC-H** (scale factor 10, 16 threads; the count of E096, `../096-packed-build-values/raw/count.txt`, taken from the source of E095): 46 unchained joins with
24,448,277 build rows. 4 of them have a tuple of 32 bytes (queries 3, 8, 8 and 11). All 4 pack into 64 bits since E096, so none is left for a shared key word.

So the number of joins that would get a smaller tuple is 0 of the shapes and 0 of TPC-H, and rule (a) below cannot hold.

**Packing 4 or more columns**, which are stored as rows today: of the TPC-H joins with rows, 4 hold no string and no `HUGEINT` column. One has a single
`DECIMAL(38,4)` of 1 row (query 15), two hold an aggregate state (query 18, 624 rows each), and one has four columns that could be packed (query 8:
`DATE`, `BIGINT`, `DECIMAL(15,2)`, `DECIMAL(15,2)`, 122,404 rows, 0.5 % of all build rows). The count has no ranges for row columns, so whether these four fit into
64 bits is not known. Every other join with rows holds a string or a `HUGEINT`, which this layout cannot store.

## Rules (as given before the count, against `packed4` with a copy as control)

(a) With 1 thread `sparse_three_columns` at least 5 % faster. (b) With 1 thread no shape loses more than 2 %, (c) with 16 threads none more than 3 %, each unless the
control differs by more. (d) TPC-H ratio at most 1.01 with 16 and with 1 thread. (e) Peak memory at most +3 %. (f) Comparisons, the daily gate and the sanitizers
clean.

## Decision

Not implemented. A second tuple type with a masked key comparison, a second word in the layout and a range check of the key would serve no measured query. The source
is that of E096.

It would be worth a new look with a workload whose build keys are small and not dense (for dense keys the table stores no keys) and whose values need 65 to 96 bits.
