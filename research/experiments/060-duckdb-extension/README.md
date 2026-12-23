# E060: can a DuckDB extension replace a join?

Status: answered, yes (2026-12-23). Step C1 of `planning/plan.md`.

## Question

Can an extension replace a join of an ordinary SQL query by an operator with the unchained hash table, without a change of DuckDB?

## Result

Yes, with DuckDB 2.0.1. An optimizer extension gets the plan after DuckDB's own optimizer. It replaces inner joins on one integer key
by a `LogicalExtensionOperator`, which creates a physical operator of its own. The code is in `duckdb_extension/`.

`duckdb_extension/test/compare_joins.sh` runs 38 queries with 1 and 8 threads (`comparison.txt`). All 76 comparisons return the same
result with the unchained join as with DuckDB's join: random keys with duplicates, NULLs and negative values, an empty side, 25'000'000
matches of one key, a build side of 400'000 rows, seven integer and date types, and the 22 TPC-H queries at scale factor 0.1. 16 of the
22 TPC-H queries contain at least one replaced join.

The saved run used a build with AddressSanitizer, UndefinedBehaviorSanitizer and DuckDB's internal checks (`FORCE_ASSERT`), without
leak detection. ThreadSanitizer was not used for the extension.

The extension already contains a part of step C2 (E061): from 100'000 build rows on, several threads build the table.

Times are not part of this experiment (see E062).
