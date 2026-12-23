# DuckDB extension with the unchained hash table

The extension `unchained` replaces suitable hash joins in ordinary SQL queries by a join with `dse::UnchainedHashTable`. DuckDB
itself is not changed. It is written for DuckDB 2.0.1 (commit `8d78114e90`), whose internal interfaces it uses.

A join is suitable if it is an inner join with one equality between two columns of the same integer type of at most 64 bits
(also dates and small decimals, which DuckDB stores as integers). DuckDB computes all other joins itself.

`SET unchained_join = false` turns the replacement off. `EXPLAIN` shows the operator as `Unchained Join`.

## Build and test

```sh
git clone --depth 1 --branch v2.0.1 https://github.com/duckdb/duckdb
cmake -S duckdb -B duckdb/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_UNITTESTS=OFF \
  -DDUCKDB_EXTENSION_CONFIGS="$PWD/duckdb_extension/extension_config.cmake"
cmake --build duckdb/build
duckdb_extension/test/compare_joins.sh duckdb/build/duckdb /tmp/unchained-test
```

The test runs 16 queries on generated tables and the 22 TPC-H queries, each with 1 and 8 threads and with the replacement on and
off. It compares the results and, for the generated tables, the number of replaced joins. `make daily` does not build the extension.

## How it works

1. `unchained_extension.cpp`: after DuckDB's optimizer, every suitable `LogicalComparisonJoin` becomes a `LogicalUnchainedJoin`.
2. `logical_unchained_join.cpp`: resolves the columns and creates the physical operator.
3. `physical_unchained_join.cpp`: the build side stores its columns in DuckDB's row format; the hash table holds the key and the
   address of each row, 16 bytes together. The probe side probes one chunk of up to 2'048 rows at a time.
4. `scan_filters.cpp`: sends the range of the build keys, and a bitmap or a Bloom filter of them, to the scan of the probe side, by the
   rules of DuckDB's own join.

## Limitations

- From 100'000 build rows on, the table is built by threads of its own, as many as DuckDB uses, and not by DuckDB's scheduler.
- The build side must fit into memory. DuckDB's memory limit covers the rows, but not the hash table.
- If the build keys span at most 1'048'576 values, DuckDB's join uses an array instead of a hash table and is faster than this
  extension, for example for customer and part at scale factor 1.
