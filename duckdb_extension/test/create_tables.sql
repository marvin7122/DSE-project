-- Tables for compare_joins.sh: random keys with duplicates and NULLs, negative keys, an empty table, and TPC-H.
SELECT setseed(0.42);
CREATE TABLE build_rows AS
  SELECT CASE WHEN random() < 0.05 THEN NULL ELSE (random() * 40000)::BIGINT - 20000 END AS k,
         i AS id, 'text of build row ' || i AS long_text,
         CASE WHEN i % 7 = 0 THEN NULL ELSE i * 0.5 END AS nullable_value
  FROM range(60000) AS r(i);
CREATE TABLE probe_rows AS
  SELECT CASE WHEN random() < 0.05 THEN NULL ELSE (random() * 60000)::BIGINT - 30000 END AS k, i AS id, i % 100 AS bucket
  FROM range(400000) AS r(i);
CREATE TABLE same_key AS SELECT 7::BIGINT AS k, i AS id FROM range(5000) AS r(i);
-- The keys are too far apart for a bitmap, so that the join sends a Bloom filter to the scan.
CREATE TABLE sparse_build AS SELECT i * 1000003 AS k, i AS id FROM range(300000) AS r(i);
CREATE TABLE sparse_probe AS SELECT (i * 7919 % 900000) * 1000003 AS k, i AS id FROM range(900000) AS r(i);
-- One column per type that fits into a build tuple, with and without NULLs, large enough for a parallel build.
CREATE TABLE value_rows AS
  SELECT i % 150000 AS k, i * 9223372036854 - 922337203685477000 AS i64, small::UTINYINT AS u8, (i % 3 = 0) AS flag,
         (i % 251 - 125)::TINYINT AS i8, (i % 60001 - 30000)::SMALLINT AS i16, (i * 7 - 700000)::INTEGER AS i32,
         i::UBIGINT + 18446744073709000000 AS u64, (i / 7)::FLOAT AS f32, (i / -7)::DOUBLE AS f64,
         (i - 100000)::DECIMAL(15, 2) AS amount, DATE '1970-01-01' + (i % 50000 - 25000)::INTEGER AS day,
         TIMESTAMP '2000-01-01' + INTERVAL (i) SECOND AS moment,
         CASE WHEN i % 5 <> 0 THEN i - 100000 END AS null_i64, CASE WHEN i % 5 <> 0 THEN (i % 3 = 0) END AS null_flag,
         CASE WHEN i % 5 <> 0 THEN (i / 7)::DOUBLE END AS null_f64,
         CASE WHEN i = 199999 THEN NULL ELSE i END AS one_null,
         NULL::INTEGER AS only_null, 'text ' || i AS long_text
  FROM (SELECT i, (i % 256) AS small FROM range(200000) AS r(i));
-- One row per key of value_rows, for the queries of having.txt that pass an aggregate state on.
CREATE TABLE state_keys AS SELECT i AS k FROM range(150000) AS r(i);
-- 64-bit values at the ends of their range: `lowest` and `highest` span few numbers, `full` spans all of them.
CREATE TABLE extreme_rows AS
  SELECT i % 30000 AS k, (-9223372036854775808 + i % 1000)::BIGINT AS lowest, (9223372036854775807 - i % 1000)::BIGINT AS highest,
         (CASE i % 2 WHEN 0 THEN -9223372036854775808 + i ELSE 9223372036854775807 - i END)::BIGINT AS full_range,
         (i % 2 * 18446744073709551615)::UBIGINT AS full_unsigned, 42 AS single
  FROM range(40000) AS r(i);
-- Tables that the comparisons of changes.txt change; each of them works on a copy of the database.
CREATE TABLE changed_build AS SELECT i AS k, i % 7 AS k2, i AS x, -i AS y FROM range(1000) AS r(i);
CREATE TABLE changed_probe AS SELECT i % 2000 AS k, (i % 2000) % 7 AS k2 FROM range(100000) AS r(i);
CREATE TABLE changed_groups AS SELECT (i % 100000)::INTEGER AS k, (i % 3)::INTEGER AS v FROM range(400000) AS r(i);
CREATE TABLE no_rows (k BIGINT, id BIGINT);
CREATE TABLE typed_rows AS
  SELECT ((i * 7919) % 200 - 100)::TINYINT AS k8, ((i * 7919) % 60000 - 30000)::SMALLINT AS k16,
         ((i * 7919) % 100000 - 50000)::INTEGER AS k32, ((i * 7919) % 100000)::UINTEGER AS u32,
         ((i * 7919) % 100000)::UBIGINT AS u64, DATE '1970-01-01' + ((i * 7919) % 100000)::INTEGER AS day,
         ((i * 7919) % 100000)::HUGEINT AS k128, i AS id
  FROM range(20000) AS r(i);
-- Texts on the build side: short ones are inside of DuckDB's `string_t` (at most 12 bytes), long ones are not. The keys
-- below 50000 have two rows each.
CREATE TABLE text_rows AS
  SELECT i % 150000 AS k, i AS id, 's' || i AS short_text, 'a long text of build row ' || i AS long_text,
         CASE i % 3 WHEN 0 THEN 's' || i WHEN 1 THEN 'a long text of build row ' || i ELSE repeat('x', i % 40) END AS mixed_text,
         CASE i % 5 WHEN 0 THEN NULL WHEN 1 THEN '' ELSE 'text of row ' || i END AS null_or_empty,
         CASE WHEN i % 7 <> 0 THEN i END AS null_number,
         CASE i % 4 WHEN 0 THEN NULL WHEN 1 THEN ''::BLOB WHEN 2 THEN repeat('\x00'::BLOB, i % 30)
           ELSE '\x00ab\x00'::BLOB || encode('row ' || i) END AS zero_blob
  FROM range(200000) AS r(i);
-- One key column per integer type, for the right semi and anti joins, which read a key column of the probe side without
-- NULL directly. A key is made of a number `m`. Each part of the view `one_key_probe` has keys that decide the result:
-- a flat vector without NULL (m up to 60), a dictionary (m 61 to 65; reading its values without the list of rows gives 66
-- or 68), a constant vector (m 70), and the same three with NULL. The keys 0 and the smallest value of a type are on the
-- build side only, so that a NULL that is read as a value can match them.
CREATE TABLE one_key_numbers AS
  SELECT 'flat' AS part, i AS id, i % 60 + 1 AS m FROM range(20000) AS r(i)
  UNION ALL
  SELECT 'dictionary', i, CASE WHEN i % 3 = 1 THEN i % 5 + 61 ELSE i % 3 + 66 END FROM range(20000) AS r(i)
  UNION ALL
  SELECT 'nullable', i, CASE WHEN i % 7 <> 0 THEN i % 60 + 1 END FROM range(20000) AS r(i)
  UNION ALL
  SELECT 'build', m, m FROM range(1, 81) AS r(m);
CREATE TABLE one_key_typed AS
  SELECT part, id, s::TINYINT AS i8, (s * 300)::SMALLINT AS i16, (s * 20000000)::INTEGER AS i32,
         (s * 100000000000000000)::BIGINT AS i64, (m + 150)::UTINYINT AS u8, (m * 600)::USMALLINT AS u16,
         (m * 40000000)::UINTEGER AS u32, m::UBIGINT * 200000000000000000::UBIGINT AS u64, (m % 3)::INTEGER AS y
  FROM (SELECT *, CASE WHEN m % 2 = 1 THEN m ELSE -m END AS s FROM one_key_numbers);
CREATE TABLE one_key_flat AS SELECT * EXCLUDE (part) FROM one_key_typed WHERE part = 'flat';
CREATE TABLE one_key_dictionary AS SELECT * EXCLUDE (part) FROM one_key_typed WHERE part = 'dictionary';
CREATE TABLE one_key_nullable AS SELECT * EXCLUDE (part) FROM one_key_typed WHERE part = 'nullable';
CREATE VIEW one_key_probe AS
  SELECT * FROM one_key_flat
  UNION ALL SELECT * FROM one_key_dictionary WHERE id % 3 = 1
  UNION ALL SELECT i, -70::TINYINT, -21000::SMALLINT, -1400000000::INTEGER, -7000000000000000000::BIGINT, 220::UTINYINT,
                   42000::USMALLINT, 2800000000::UINTEGER, 14000000000000000000::UBIGINT, 1::INTEGER
            FROM range(3000) AS r(i)
  UNION ALL SELECT * FROM one_key_nullable
  UNION ALL SELECT * FROM one_key_nullable WHERE id % 3 = 1
  UNION ALL SELECT i, NULL::TINYINT, NULL::SMALLINT, NULL::INTEGER, NULL::BIGINT, NULL::UTINYINT, NULL::USMALLINT,
                   NULL::UINTEGER, NULL::UBIGINT, NULL::INTEGER
            FROM range(3000) AS r(i);
CREATE TABLE one_key_build AS
  SELECT id, i8, i16, i32, i64, u8, u16, u32, u64, (id % 5)::INTEGER AS x FROM one_key_typed WHERE part = 'build';
INSERT INTO one_key_build VALUES
  (81, 0, 0, 0, 0, 0, 0, 0, 0, 1),
  (82, -128, -32768, -2147483648, -9223372036854775808, NULL, NULL, NULL, NULL, 2),
  (83, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 3);
-- Joins on several key columns, for filters.txt. The build side has few of the values of `k1`, `k2` and `day`, so that
-- a filter per column removes probe rows, and rows of the probe side that pass every filter can still be without a
-- match. Both sides have NULL in one column, in another one and in several.
CREATE TABLE several_probe AS
  SELECT CASE WHEN i % 37 <> 0 THEN (i * 7919 % 20011 - 10000)::BIGINT END AS k1,
         CASE WHEN i % 41 <> 0 THEN (i * 104729 % 5003 - 2500)::INTEGER END AS k2,
         DATE '2000-01-01' + (i % 9973)::INTEGER AS day, (i % 100000)::UBIGINT AS wide, (i % 7)::TINYINT AS tiny,
         (i % 5)::TINYINT AS tiny2,
         (i * 7919 % 900000) * 1000003 AS far, i AS id
  FROM range(600000) AS r(i);
CREATE TABLE several_build AS
  SELECT CASE WHEN id % 53 <> 0 THEN k1 END AS k1, CASE WHEN id % 59 <> 0 THEN k2 END AS k2, day, wide, tiny, tiny2, far, id,
         k1 AS k1_again
  FROM several_probe WHERE id % 397 = 0;
-- For beside_rows.txt: 2^18 rows, so that the numbers of the rows take 18 + 11 bits and leave 35 bits for integers.
-- The keys below 62144 have two rows. `widest` needs exactly 35 bits, `too_wide` 36, and `half_17` and `half_18` need
-- 35 together. The text is too long to be inside of the row, and there are enough rows for many blocks and segments.
CREATE TABLE beside_build AS
  SELECT i % 200000 AS k, i AS id, (i % 100)::INTEGER AS small, CASE WHEN i % 7 <> 0 THEN (i % 1000 - 500)::INTEGER END AS null_small,
         (-9223372036854775808 + i % 1000)::BIGINT AS lowest, (9223372036854775807 - i % 1000)::BIGINT AS highest,
         CASE WHEN i = 1 THEN 34359738366 ELSE i END::BIGINT AS widest,
         CASE WHEN i = 1 THEN 34359738367 ELSE i END::BIGINT AS too_wide,
         (i % 131071)::INTEGER AS half_17, (i % 262143)::INTEGER AS half_18, (i * 7 % 262143)::INTEGER AS other_18,
         'text of the build row ' || i AS long_text,
         CASE i % 5 WHEN 0 THEN NULL WHEN 1 THEN '' WHEN 2 THEN 's' || i ELSE 'text of row ' || i END AS null_text
  FROM range(262144) AS r(i);
CREATE TABLE beside_probe AS SELECT i % 250000 AS k, i AS id FROM range(2000000) AS r(i);
CREATE TABLE beside_small AS SELECT * FROM beside_build WHERE id < 1000;
CALL dbgen(sf = 0.1);
