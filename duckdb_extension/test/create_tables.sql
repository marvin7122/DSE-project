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
CREATE TABLE no_rows (k BIGINT, id BIGINT);
CREATE TABLE typed_rows AS
  SELECT ((i * 7919) % 200 - 100)::TINYINT AS k8, ((i * 7919) % 60000 - 30000)::SMALLINT AS k16,
         ((i * 7919) % 100000 - 50000)::INTEGER AS k32, ((i * 7919) % 100000)::UINTEGER AS u32,
         ((i * 7919) % 100000)::UBIGINT AS u64, DATE '1970-01-01' + ((i * 7919) % 100000)::INTEGER AS day,
         ((i * 7919) % 100000)::HUGEINT AS k128, i AS id
  FROM range(20000) AS r(i);
CALL dbgen(sf = 0.1);
