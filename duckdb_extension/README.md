# DuckDB extension with the unchained hash table

The extension `unchained` replaces suitable hash joins in ordinary SQL queries by a join with the tables of this project: the
unchained table of Birler et al. and two tables for unique or dense keys (see below). DuckDB itself is not changed. It is written for DuckDB 2.0.1 (commit `8d78114e90`), whose internal interfaces it uses.

Two kinds of joins are suitable. All compared columns must have the same integer type of at most 64 bits on both sides; this includes
dates and small decimals, which DuckDB stores as integers.

- Inner joins and semi joins whose conditions are all equalities. Several key columns are packed into one 64-bit number; this needs their
  ranges from DuckDB's statistics, and the ranges must fit (E076, E077).
- Semi and anti joins that return rows of the build side (`RIGHT_SEMI` and `RIGHT_ANTI` in DuckDB's plans), with one key, compared with
  `=` or `IS NOT DISTINCT FROM`, and at most one more condition, `<>` or `IS DISTINCT FROM` (E078).

DuckDB computes all other joins itself.

`SET unchained_join = false` turns the replacement off. `EXPLAIN` shows the operator as `Unchained Join`.

`SET unchained_aggregate = true` also replaces suitable aggregations (off by default, because this is not a join, E081): `GROUP BY` with one integer key and only
`sum` over integers or decimals and `count`, if DuckDB's statistics show 65'537 to 2^30 possible keys and at most 4 per input row. The operator
`Dense Aggregate` keeps the results in arrays with one place per possible key.

## Build and test

```sh
git clone --depth 1 --branch v2.0.1 https://github.com/duckdb/duckdb
cmake -S duckdb -B duckdb/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_UNITTESTS=OFF \
  -DDUCKDB_EXTENSION_CONFIGS="$PWD/duckdb_extension/extension_config.cmake"
cmake --build duckdb/build
duckdb_extension/test/compare_joins.sh duckdb/build/duckdb /tmp/unchained-test
```

The test runs 108 queries for joins, 12 that change tables (`changes.txt`), 20 that send filters to scans (`filters.txt`), 24 for aggregations, 44 with a `HAVING` above an aggregation (`having.txt`), 15 for integers beside a row number
(`beside_rows.txt`), and the 22 TPC-H queries for both, each with 1 and 8 threads and with the replacement on and off.
It compares the results and, for the first two groups, the number of replaced operators. `make daily` does not build the extension.

## How it works

1. `unchained_extension.cpp`: after DuckDB's optimizer, every suitable `LogicalComparisonJoin` becomes a `LogicalUnchainedJoin` or a
   `LogicalRightJoin`.
2. `logical_unchained_join.cpp` and `logical_right_join.cpp`: resolve the columns and create the physical operator.
3. `physical_unchained_join.cpp`: collects one build tuple per row, builds the table and probes it with one chunk of up to 2'048 rows
   at a time. A tuple has 16 bytes, the key and one value, or 32 bytes, the key and three values. The values are the other build columns
   of the output. If there are more than three, or one is larger than 8 bytes, the value is the address of a row in DuckDB's row
   format. The output takes the build key from the probe side. Two or three integer values share the one value of a tuple of 16 bytes
   if the ranges in the column statistics (`column_ranges.cpp`) fit into 64 bits together (`../src/packed_values.h`).
   An inner join with a large build side that stores rows keeps up to three integers in the tuple all the same, beside a number of the
   row instead of its address (`../src/row_numbers.h`), if a table scan bounds the build rows and the bits fit (E125).
4. `physical_right_join.cpp`: computes the semi and anti joins that return rows of the build side. The table maps a key to the numbers of
   its build rows, and a probe row marks the rows that it matches. Afterwards the operator returns the rows with or without a mark.
5. `join_table.cpp`: chooses and builds the table. `row_storage.cpp`: keeps build columns in DuckDB's row format.
6. `tuple_values.cpp`: stores the values of the build columns in the tuples and reads them back, also with NULL.
7. `logical_dense_aggregate.cpp`, `physical_dense_aggregate.cpp`, `dense_groups.h`: the aggregation on dense keys.
8. `scan_filters.cpp`: sends the range of the build keys, and a bitmap or a Bloom filter of them, to the scan of the probe side, by the
   rules of DuckDB's own join. With several key columns, every column gets its own bitmap or Bloom filter, unless its values are more
   than half of their range; DuckDB's own join sends only the ranges then (E114).

The join chooses the table when it knows all build keys:

| Build keys | Table | Reason |
|---|---|---|
| at most 32 possible keys per tuple between the smallest and the largest | `BasicDenseKeyTable` | needs no hash and stores no keys (E067) |
| others, all different | `BasicBucketTable` | one access to main memory per probe instead of two (E072) |
| others, with duplicates | `BasicUnchainedHashTable` | duplicates lie next to each other |

## Check for data races

Configure DuckDB with `-DENABLE_THREAD_SANITIZER=1 -DENABLE_SANITIZER=0 -DENABLE_UBSAN=0 -DENABLE_JEMALLOC=OFF` and run the same test under
`setarch -R` with `TSAN_OPTIONS="suppressions=duckdb/.sanitizer-thread-suppressions.txt exitcode=66"`, so that a report fails the query.

## Limitations

- The arrays of `Dense Aggregate` are not covered by DuckDB's memory limit.
- From 100'000 build rows on, the table is built by threads of its own, as many as DuckDB uses, and not by DuckDB's scheduler.
- The build side must fit into memory. DuckDB's memory limit covers the rows, but not the hash table.
- At scale factor 1 with one thread, DuckDB's array for dense keys is still faster for the joins with customer and part (E069).
