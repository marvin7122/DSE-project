-- Dump TPC-H key columns as the raw key traces that `bench/tpch_replay_bench` replays (experiment 033).
--
-- What this produces, in the current working directory of the DuckDB process: for each trace pair a
-- `<trace>.build.u64` and a `<trace>.probe.u64` file, each a sequence of raw little-endian uint64 keys,
-- one per source row, in source-row order, with no header and no separator; plus `trace_manifest.csv`
-- with the row counts and the expected match count (the SQL join pair count) of every pair. The result
-- of a replay is a "TPC-H-derived key trace" result, never a TPC-H result: no TPC-H query runs here.
--
-- How to run:
--   1. Install the DuckDB CLI (https://duckdb.org/docs/installation/), version 2.0.1 is the version this
--      script was verified with (below). `tpchgen-cli` (the standalone TPC-H generator) also exists, but
--      it writes `.tbl` text files, not a DuckDB database; this script uses DuckDB's own `tpch`
--      extension, whose `dbgen` call generates the same TPC-H tables directly (DuckDB documentation:
--      https://duckdb.org/docs/2.0/extensions/tpch.html), so no `.tbl` loading step is needed.
--   2. Choose the scale factor in the `CALL dbgen(sf = ...)` line below (SF1: 1'500'000 orders rows and
--      about 6'000'000 lineitem rows; SF0.01: 15'000 and 60'175, for a smoke run).
--   3. Run the script from an empty output directory against a fresh database file (`dbgen` refuses to
--      run twice into the same database), for example:
--        mkdir traces-sf1 && duckdb traces-sf1/tpch.duckdb < tools/dump_tpch_keys.sql
--      when run from the repository root, every output file lands in the repository root (DuckDB resolves
--      the COPY targets against its working directory), so run it with the output directory as the
--      working directory instead: `duckdb tpch.duckdb < /path/to/dump_tpch_keys.sql` inside that directory.
--   4. Replay one pair, with the manifest's match count as the third argument:
--        build/release/tpch_replay_bench orders_lineitem.build.u64 orders_lineitem.probe.u64 <expected_matches>
--
-- How the raw binary export works, and what was verified about it:
--   DuckDB's COPY statement has no "raw uint64" format. It does have a BLOB format: "COPY ... TO exports
--   data from DuckDB to an external CSV, Parquet, JSON, or BLOB file", and the BLOB section states that
--   the statement selects "a single column" that "must be cast to the BLOB data type"
--   (https://duckdb.org/docs/2.0/sql/statements/copy.html, read 2026-12-21). The macro below turns one key
--   into the 8-byte BLOB that holds the key in little-endian order: byte 0 (written first) is the least
--   significant byte, `(key >> 8*i) & 255` is byte `i`, `hex` spells a byte without a leading zero so
--   `lpad(..., 2, '0')` pads it, and `unhex` turns the two hex digits back into the byte
--   (`hex`, `unhex`, and blob concatenation with `||`: https://duckdb.org/docs/2.0/sql/functions/blob.html).
--   `::UBIGINT` widens the 32-bit signed TPC-H `INTEGER` keys to 64 bits before the shifts; every TPC-H
--   key is positive, so the widening preserves the value, and the upper 4 bytes come out as zero.
--   A key column is never exported as CSV: a CSV step would need a second, unverified converter between
--   DuckDB and the bench, and this script plus `load_key_column` are the whole path.
--
--   Verified empirically on 2026-12-21 with DuckDB 2.0.1 (the Python client in a throwaway virtual
--   environment; nothing was installed system-wide):
--   - `le_u64(k)` equals Python's `struct.pack('<Q', k)` for k in
--     {0, 1, 255, 256, 600000, 0x0102030405060708, 2^64 - 1}, including on an `INTEGER` column.
--   - `COPY (SELECT le_u64(k) FROM ...)` over 3 rows writes exactly 24 bytes: the 8-byte blobs
--     concatenated with no separator, newline, or length prefix, and the file unpacks as `<3Q` back to
--     the 3 keys in row order. The documentation does not state the no-separator property; this test is
--     the evidence for it, so re-run an equivalent check after a DuckDB upgrade before trusting a dump.
--   - `CALL dbgen(sf = 0.01)` generates 15'000 orders, 60'175 lineitem, 1'500 customer, and 2'000 part
--     rows, and this whole script (with sf = 0.01) was replayed end to end through `tpch_replay_bench`
--     with the manifest counts enforced (experiment 033, local smoke run, not a measurement).
--
-- Row order is part of the trace (a clustered probe order is one of the two properties experiment 033
-- tests), so the dump keeps the `dbgen` row order instead of sorting by key: `preserve_insertion_order`
-- is on (it is DuckDB's default) and the dump runs on one thread, so no parallel scan can interleave the
-- rows of a column differently between two dumps. Do not add an `ORDER BY` on the key: for
-- `lineitem.l_partkey` that would destroy exactly the order under test.
--
-- The macro repeats its argument once per output byte, so pass a plain column name, never an expression
-- with a cost or a side effect. The TPC-H key columns below are `NOT NULL` key columns; a `NULL` key
-- would make `le_u64` return `NULL` and the BLOB writer has no byte representation for that, so a dump
-- over a nullable column must filter or reject `NULL`s first instead of relying on this script.

INSTALL tpch;
LOAD tpch;

-- The one scale-factor choice of the dump: edit `sf` here, and record the value with the output files.
CALL dbgen(sf = 1);

SET preserve_insertion_order = true;
SET threads = 1;

CREATE MACRO le_u64(key) AS
       unhex(lpad(hex((key::UBIGINT >>  0) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >>  8) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >> 16) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >> 24) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >> 32) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >> 40) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >> 48) & 255), 2, '0'))
    || unhex(lpad(hex((key::UBIGINT >> 56) & 255), 2, '0'));

-- Sanity check for a new DuckDB version (uncomment, expect one row `true`, then comment out again):
-- SELECT octet_length(le_u64(258)) = 8 AND le_u64(258) = unhex('0201000000000000') AS le_u64_is_little_endian;

-- Trace `orders_lineitem`: clustered probes (the lineitem rows of one order are consecutive), every probe
-- hits, about 4 probe rows per build key.
COPY (SELECT le_u64(o_orderkey) FROM orders)   TO 'orders_lineitem.build.u64' (FORMAT BLOB);
COPY (SELECT le_u64(l_orderkey) FROM lineitem) TO 'orders_lineitem.probe.u64' (FORMAT BLOB);

-- Trace `customer_orders`: about 10 probe rows per build key, every probe hits.
COPY (SELECT le_u64(c_custkey) FROM customer) TO 'customer_orders.build.u64' (FORMAT BLOB);
COPY (SELECT le_u64(o_custkey) FROM orders)   TO 'customer_orders.probe.u64' (FORMAT BLOB);

-- Trace `part_lineitem`: a large probe side over a small build side, every probe hits.
COPY (SELECT le_u64(p_partkey) FROM part)     TO 'part_lineitem.build.u64' (FORMAT BLOB);
COPY (SELECT le_u64(l_partkey) FROM lineitem) TO 'part_lineitem.probe.u64' (FORMAT BLOB);

-- Trace `orders_selective_lineitem`: the selective variant. The build side applies the `o_orderdate`
-- filter of TPC-H Q3, the probe side stays all of `lineitem`, so roughly half of the probes miss and the
-- misses arrive in runs of one order's rows.
COPY (SELECT le_u64(o_orderkey) FROM orders WHERE o_orderdate < DATE '1995-03-15')
    TO 'orders_selective_lineitem.build.u64' (FORMAT BLOB);
COPY (SELECT le_u64(l_orderkey) FROM lineitem) TO 'orders_selective_lineitem.probe.u64' (FORMAT BLOB);

-- The manifest: the CSV format is used only for this human-readable count table, never for a key column.
-- `expected_matches` counts join pairs (probe row, matching build row), which is the same number the
-- replay bench reports as its match total (the sum over probes of the per-probe match count), so the
-- manifest value can be passed to the bench as its third argument verbatim.
COPY (
    SELECT 'orders_lineitem' AS trace,
           (SELECT count(*) FROM orders) AS build_rows,
           (SELECT count(DISTINCT o_orderkey) FROM orders) AS distinct_build_keys,
           (SELECT count(*) FROM lineitem) AS probe_rows,
           (SELECT count(*) FROM lineitem JOIN orders ON l_orderkey = o_orderkey) AS expected_matches
    UNION ALL
    SELECT 'customer_orders',
           (SELECT count(*) FROM customer),
           (SELECT count(DISTINCT c_custkey) FROM customer),
           (SELECT count(*) FROM orders),
           (SELECT count(*) FROM orders JOIN customer ON o_custkey = c_custkey)
    UNION ALL
    SELECT 'part_lineitem',
           (SELECT count(*) FROM part),
           (SELECT count(DISTINCT p_partkey) FROM part),
           (SELECT count(*) FROM lineitem),
           (SELECT count(*) FROM lineitem JOIN part ON l_partkey = p_partkey)
    UNION ALL
    SELECT 'orders_selective_lineitem',
           (SELECT count(*) FROM orders WHERE o_orderdate < DATE '1995-03-15'),
           (SELECT count(DISTINCT o_orderkey) FROM orders WHERE o_orderdate < DATE '1995-03-15'),
           (SELECT count(*) FROM lineitem),
           (SELECT count(*) FROM lineitem JOIN orders ON l_orderkey = o_orderkey
             WHERE o_orderdate < DATE '1995-03-15')
) TO 'trace_manifest.csv' (HEADER, DELIMITER ',');
