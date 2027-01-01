# E129: build columns as dictionary vectors (idea 80), count and bound

Status: done (bound, no source change). Verdict: NO-GO by the committed rule, narrowly (section "Verdict").

## Question

E128: TPC-DS queries 99, 62, 22, 2, 59, 57 and 47 are slower with our join than with DuckDB's. The suspected cause is
that DuckDB's perfect hash join returns build columns as dictionary vectors and ours copies every value into a flat
vector. Does returning dictionary vectors remove the losses, and does it cost something elsewhere?

A dictionary needs no unique keys: the payload of a build tuple only has to name its build row, and the columns of the
build side have to live as long as the join.

## Count (before any timing, `raw/count.csv`)

`raw/count.patch` on main (E125, E127): per join the build columns, build rows, distinct keys and matches; the consumer
from `EXPLAIN (ANALYZE, FORMAT json)`. TPC-DS SF 10, TPC-H SF 10 and the ten shapes, 16 threads (`raw/count.sh`).

535 joins run in our operator (479 in TPC-DS, 46 in TPC-H, 10 in the shapes), 19 of them semi joins without build
columns. 292 inner joins return a build column that is not the key; 85 of these have build keys that are not unique.
Returned build columns: 276 `VARCHAR`, 227 `BIGINT`, 142 `DECIMAL`, 70 others.

| Rule | Build rows at most | Joins | Queries TPC-DS / TPC-H / shapes |
|---|---:|---:|---|
| (a) text columns | 2,048 | 67 | 38 / 6 / 0 |
| (a) text columns | 20,000 | 84 | 40 / 7 / 0 |
| (a) text columns | 1,048,576 | 133 | 62 / 8 / 0 |
| (a) text columns | any | 136 | 62 / 9 / 2 |
| (b) all build columns | 2,048 | 126 | 56 / 8 / 0 |
| (b) all build columns | 20,000 | 163 | 63 / 10 / 0 |
| (b) all build columns | 1,048,576 | 270 | 86 / 12 / 0 |
| (b) all build columns | any | 291 | 86 / 14 / 10 |

The first consumer above the join (projections, filters and further joins on their probe side skipped), for the 137
joins with a text column (one of them has only the key): 76 `HASH_GROUP_BY`, 32 the build side of our join, 8 the build
side of DuckDB's join, 8 `CTE`, 5 `TOP_N`, 3 `UNION`, 3 `UNGROUPED_AGGREGATE`, 1 `NESTED_LOOP_JOIN`, 1
`PERFECT_HASH_GROUP_BY`.

Limits of DuckDB 2.0.1 for using a dictionary (read from its source):

- `VectorOperations::Hash` and `CombineHash` compute the hashes of a `VARCHAR` dictionary once per dictionary, of any
  size, with or without an id. This serves groupings by several columns.
- `GroupedAggregateHashTable::TryAddDictionaryGroups` (one group column only): with an id, dictionaries below 20,000
  entries; without an id, only if the dictionary is at most half as large as the chunk.
- A function with one dictionary argument (`ExecuteFunctionState::TryExecuteDictionaryExpression`): only with an id and
  below 20,000 entries; above 2,048 entries also only if the first chunk is more than half full.
- A caching operator keeps a dictionary across chunks only if it is a global one; other dictionaries are flattened.

## Design of the throwaway (`raw/throwaway-a.patch`)

- Decided in `Finalize`, when the build rows are known, so the planner and the build are unchanged. Up to 1,048,576
  build rows (the largest build of DuckDB's perfect hash join).
- One entry per build row, as a global dictionary with an id (`CreateReusableGlobalDictionary`), filled once.
- The payload of every build tuple becomes the ordinal of its row, above the packed values of E125 if there are any.
  Columns that stay flat find their row through a list of row addresses by ordinal.
- A: the `VARCHAR` columns of the build side leave as dictionaries; other columns as before.
- B: every build column that is not nested leaves as a dictionary, also the values of the tuples.
- The dictionaries are filled by one thread.
- Baseline `packed11`, with its copy `packed11-control` beside it.

## Checks before timing

- A trace line (`DSE_E129_TRACE`) shows in which queries a dictionary is built.
- `compare_joins.sh`: 0 failures.
- All TPC-DS and TPC-H queries give the results of `packed11` with 1 and 16 threads (TPC-DS query 39 differs in the last
  digits of a floating-point column, also in DuckDB alone).

## Timing and go rule

`research/run_gate.sh` in mode `each`, 1 and 16 threads: all queries that build a dictionary, the ten shapes, and for the
queries 99, 62, 22, 2, 59, 57, 47 also DuckDB (the binary of the baseline with both replacements off, as in E128). Peak
memory of the affected queries. Ratios and 95 % intervals from `bench/query_gate.cpp`.

GO if with 1 thread the queries 99, 62 and 22 each lose at least half of their excess over DuckDB, and no query of
TPC-DS or TPC-H and no shape gets slower by more than 2 % (an upper limit of the interval above that is "open" and gets
more rounds), or if a rule that is stated from properties of the data, not from query names, such as "text only" or "at
most N build rows", removes those losses.

## Expectation

- A removes more than half of the excess of queries 99 and 62 (three dictionaries of 10 to 42 entries below a grouping
  by three columns) and of query 22 (four columns of 102,000 items; only the cached hashes help at this size).
- Queries 2 and 59 gain less: their texts are compared in `CASE` expressions, and it is not clear that a comparison runs
  on the dictionary only.
- Possible losses: joins with many build rows and few matches (the whole build side is gathered), and consumers that
  flatten the dictionary again (a build side of a join), where the selection is one more step.
- B gains nothing over A in the target queries and risks more, because integers of the tuple get one more indirection.

## Results (server, 2027-01-01)

### Checks before timing

A and B: `compare_joins.sh` 552 ok, 0 failures each; 108 extra comparisons on NULL and empty texts, repeated build
keys, filters above the join, few matches per chunk and empty build sides equal. Every TPC-DS and TPC-H query and shape
gives the sorted output of `packed11` with 1 and 16 threads, except query 39 with 16 threads (last digits of a
floating-point column, at most 4.4e-16; DuckDB does the same against itself). A builds a dictionary in 70 queries
(62 TPC-DS, 8 TPC-H), B in 98. The same checks of the rule variants r1 and r2: 552 ok each, 0 failures, results equal.
Files: `raw/checks-summary.txt`, `raw/result-equality*.csv`.

### Target queries

Ours / DuckDB (20 % trimmed mean of paired ratios, 7 rounds). B and A come from the run `targets`, r2 from the run
`rule`.

| Query | packed11, 1 thread | A | B | r2 | packed11, 16 threads | A | B | r2 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 99 | 1.91 | 1.05 | 1.05 | 1.04 | 1.55 | 1.05 | 0.98 | 1.00 |
| 62 | 1.55 | 1.02 | 1.02 | 1.01 | 1.33 | 1.01 | 1.06 | 0.90 |
| 22 | 1.31 | 1.00 | 1.01 | 1.01 | 1.03 | 0.99 | 1.00 | 0.96 |
| 2 | 1.23 | 1.02 | 1.02 | 1.02 | 1.17 | 1.00 | 0.95 | 0.97 |
| 59 | 1.15 | 1.01 | 1.01 | 1.02 | 1.11 | 1.00 | 1.02 | 1.01 |
| 57 | 1.15 | 1.01 | 1.01 | 1.10 | 1.06 | 1.00 | 1.00 | 1.02 |
| 47 | 1.13 | 1.03 | 1.03 | 1.02 | 0.97 | 0.96 | 0.99 | 1.02 |

With 1 thread A removes 94 % of the excess of query 99, 96 % of 62 and 99 % of 22; r2 96 %, 98 % and 98 %. The
dictionary is the cause that E128 suspected. Query 57 loses most of its gain under r2, because its join on 102,000
items has an estimated probe side of only 5.6 times the build side.

### Losses of A and B (no row limit below 1,048,576)

Beyond 2 % for the whole interval, with 1 thread (7 rounds, `raw/classified.txt`):

- A, 8 of 101 queries: `tpcds81` +18.8 %, 45 +7.8, 4 +6.5, 11 +6.2, 87 +5.4, 38 +5.3, 18 +4.9, 83 +4.7. With 16
  threads 19 queries, up to `tpch10` +35.5 %, `tpcds4` +34.4 %, `tpcds81` +33.1 %.
- B, 15 queries (`tpcds81` +24.2 %, 18 +13.5, 14 +11.0, `tpch10` +9.9), and 27 with 16 threads. B is nowhere clearly
  better than A, and it gives integers one more indirection. B is dropped.
- The copy `packed11-control`: 0 queries with 1 thread, 1 with 16 in the same run.

The large losses have build sides of 100,000 to 573,000 rows with text columns.

### Cost of filling a dictionary (`raw/fill.sh`, `raw/fill-summary.csv`)

N build rows with one or four texts of about 32 bytes, 20 million probe rows, M matches, `sum(length(...))` above the
join. `e129-n` is A without a row limit. Milliseconds, `packed11` to dictionaries, medians of 7 rounds.

| N | Threads, columns | M = 1,000 | M = N | M = 20,000,000 |
|---:|---|---|---|---|
| 2,048 | 1, 4 | 1.07 to 1.13 | 1.08 to 1.12 | 140 to 66 |
| 16,384 | 1, 4 | 2.26 to 2.33 | 2.38 to 2.41 | 173 to 76 |
| 131,072 | 1, 1 | 4.11 to 4.39 | 4.66 to 4.82 | 78 to 68 |
| 131,072 | 1, 4 | 12.4 to 14.1 | 14.6 to 15.9 | 194 to 161 |
| 1,048,576 | 1, 4 | 96 to 123 | 128 to 159 | 617 to 671 |
| 1,048,576 | 16, 4 | 27 to 58 | 29 to 59 | 75 to 125 |
| 4,194,304 | 16, 4 | 65 to 237 | 86 to 211 | 149 to 356 |

Filling costs about 10 ns per build row and text column, with one thread, also with 16 threads. Above about 131,000
rows a dictionary of long texts does not pay even with many matches in part of the cases (four columns, 1,048,576 rows);
at 131,072 it costs at most 1.7 ms when almost nothing matches and gains 12 to 17 % with 20 million matches.

A first run used `count(t1)`, which DuckDB turns into `count(*)`, so that no text left the join; its times are not used.

### The rules r1 and r2

Both are A with a smaller limit, decided in `Finalize`. They were chosen after the losses of A were seen.

- r1: at most 131,072 build rows (2^17).
- r2: r1, and the planner's estimate of the probe side is at least 8 times the build rows. The factor 8 was fitted to
  these data: it drops query 83 (estimates of 1.4 to 5.6 times) and keeps query 47 (11 times), and it also drops the
  item join of query 57 (5.6 times). It is not an independent result.

Measured: 24 queries that lose under A or are targets (run `rule`, 7 rounds), every other case that A did not pass (run
`more`, 7 rounds, 10 cases with 1 thread and 78 with 16), and the remaining cases of r2 with 31 rounds (run `confirm`).
Queries that A passed and that are not among these were not measured with r1 or r2.

- r1: query 83 stays slower (1 thread +4.7 %, 16 threads +16.6 %): 102,000 build rows, 7,000 to 26,000 matches.
- r2: all large losses are gone. After the confirm run, slower by more than 2 % for the whole interval:
  `tpcds20` with 1 thread +3.4 % (2.5 to 4.2; 0.5 ms of 15 ms), `tpcds76` with 16 threads +4.3 % (2.4 to 6.5;
  0.8 ms of 23 ms), `tpch2` with 16 threads +4.0 % (2.1 to 5.9; 0.65 ms of 11 ms). The copy shows none of these.
  Open: `tpcds23` and `tpch2` with 1 thread, `tpcds19` and `tpcds20` with 16, and most of the short queries of the run
  `more` with 16 threads, where 7 rounds resolve about 10 % (the copy is open in 60 of 78 cases there).
- All three losses have a build side of 7,854 to 102,000 rows and (`tpcds76`, `tpch2`) few matches in one of the
  joins, which fits the cost of filling; this was not shown by a profile of these queries.

### Memory (peak resident, median of 3 runs, `raw/memory-summary.txt`, 98 queries)

| Binary | Queries over +5 %, 1 / 16 threads | Largest |
|---|---|---|
| A | 9 / 8 | `tpcds81` +19 % (159 to 189 MiB), `tpcds38` +16 % |
| B | 12 / 8 | `tpcds81` +25 % |
| r1 | 2 / 1 | `tpcds83` +7 % |
| r2 | 1 / 0 | `tpcds22` +5 % (152 to 160 MiB) |

### What remains in queries 99, 62 and 22 (1 thread, `raw/profile.txt`, `raw/operator-times.txt`)

With A, ours takes 1.06, 1.01 and 1.01 times DuckDB's cycles (one profile per side). `Hash<string_t>`,
`EmptyString` and the text gather of `packed11` are gone, and the grouping and projections take the time DuckDB's take
(for example query 99: grouping 52.5 ms on both sides, 81 ms with `packed11`). What is left is in the join itself:
our operators take 24 ms against 20 ms of DuckDB's in query 99, 9.7 against 9.4 in 62, and 66 against 59 in 22. In 99
the lookup (`find_unique_matches`, 11 %, against 10 % of DuckDB's probe) and `SelectionVector::Slice` (5.6 % against
3.4 %: each of our joins slices the probe columns again) are the visible parts. Query 22 spends 28 % in
`StringCompress` in DuckDB and with A alike (102,000 entries are above the 20,000 up to which a function runs on the
dictionary only).

## Verdict

NO-GO by the committed rule, narrowly.

- The targets pass: queries 99, 62 and 22 lose far more than half of their excess with 1 thread.
- A and B alone fail: losses up to 19 % with 1 thread and 35 % with 16.
- Under r2 the large losses disappear, but three short queries stay 3 to 4 % slower (`tpcds20` with 1 thread,
  `tpcds76` and `tpch2` with 16), and many short cases with 16 threads stay open. The rule asks for none beyond 2 %.

## Recommendation for a final implementation

The effect is large and the cause is proven. Worth implementing, with its own full gate:

- Dictionaries for text columns only (A), at most 2^17 build rows, decided in `Finalize`. Whether the condition on the
  probe estimate is needed should be measured again with a parallel fill: the fill is the likely source of the remaining
  losses, and our team of workers can share it (ranges of 2,048 rows share no validity word, the mask is allocated
  before, texts point into the rows). Not measured.
- Design: where the build columns of a finished build side come from is one sum type in the build state,
  `std::variant<ColumnsFromRows, ColumnsAsDictionaries>`, set once in `Finalize`. `ColumnsAsDictionaries` holds the
  place of the row ordinal in the payload (above the packed values, as `RowNumberPlace`), one entry per dictionary
  column, and the row addresses by ordinal only if a column stays flat. Its only factory takes the finished tuples and
  returns nothing if there is no text column or there are too many rows, so that an ordinal without a dictionary cannot
  be represented. The probe visits the variant once per chunk. The code belongs in files of its own, beside
  `row_storage`.
- Tests: `compare_joins.sh` cases below and above the limit with NULL and empty texts and repeated keys.

## Deviations

- r1, r2, the fill measurement with its binary `e129-n`, and the runs `rule`, `more` and `confirm` are not in the method.
- The fill measurement ran beside the run `rest` (the build lock separates their rounds).
- Timing took about 3.8 hours under the lock, the memory runs about 0.25 more.
- The throwaway fills dictionaries with one thread. No sanitizer run. Release builds only, so that assertions are off.
- The extra NULL and duplicate comparisons ran for A and B, not again for r1 and r2, which differ from A in the
  condition only.
- With 16 threads, most short queries are not resolved to 2 %.

## Files

`raw/count.patch`, `count.sh`, `count.csv`, `count_analyse.py`; `throwaway-a.patch`, `throwaway-r1.patch` (r1 against
main), `r2-on-a.patch` (r2 against A); B is A with `kDictionaryAllColumns = true`, `e129-n` is A with a limit of 2^30.
Scripts: `build.sh`, `check*.sh`, `measure.sh` (`cases.txt`, `rule-queries.txt`), `memory.sh`, `fill.sh`, `profile.sh`,
and the evaluation scripts `*.py`. Data: `results.csv` (every judged ratio), `classified.txt`, `fill-summary.csv`,
`memory-summary.txt`.
