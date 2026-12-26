# E091: text values in the build tuple

Status: rejected (2026-12-26). The hypothesis and the rule were written before the measurement.

## Question

The build columns go into the tuple only if there are at most three and each fits into 64 bits. Otherwise all columns go into DuckDB's row format, the tuple holds
the address of the row, and every match reads the row from a random address. One text column is enough for that. In the shape `sparse_text`, reading the rows takes
25 % of the time with one thread. Does it help to keep a text in the tuple?

## Change

- A text (physical type `VARCHAR`) is a `duckdb::string_t` of 16 bytes: the length, four bytes of prefix, and the rest of the text or a pointer. The tuple holds it
  as two of its values. A join takes this path if its build columns need at most three values: one per column of at most 64 bits and two per text.
- Texts that are not inside of the `string_t` (more than 12 bytes) are copied into a `duckdb::StringHeap` of the build thread. `Combine` hands the heap to the
  state of the build side, which lives until the query ends.
- NULL is a first word that no valid `string_t` has: length 0 with a prefix that is not zero. DuckDB fills the unused bytes of a short text with zeros
  (`string_t(data, len)` and `string_t::Finalize` in `string_type.hpp`), and its comparison of two texts relies on this.

## Hypothesis (scale factor 10 data)

- `sparse_text`: 15 to 25 % less time with one thread, 5 to 20 % less with 16 threads.
- All other shapes are unchanged. `dense_three_columns` needs four values and keeps the rows.
- TPC-H: at most 1 % less, because reading rows takes 1.3 % there.

## Rule

The change is kept if, with 1 and with 16 threads, every round of `sparse_text` is faster than every round of the baseline, and the TPC-H ratio new/baseline with
16 threads is at most 1.01. Otherwise it is rejected.

The TPC-H ratio: per round the sum of the per-query medians of the extension (without the warming repetition), then the median over 16 rounds of the ratio paired
by round. The run is valid if a copy of the baseline binary, measured in the same rounds, gives a ratio from 0.99 to 1.01.

## Tests

New queries in `duckdb_extension/test/joins.txt` compare joins with texts on the build side with DuckDB: only short texts, only long ones, both mixed, empty texts
with NULL, NULL in a text and in a number at once, a text and a number, duplicate keys, unique and sparse keys, a semi join, `BLOB` values with zero bytes, and
queries that return the texts and blobs themselves in a fixed order.

## Result

The change is rejected: `sparse_text` got slower with both thread counts. The source is as before, and the code of the change is in `change.patch`.

Medians in ms of the extension, four rounds. Baseline is commit 552719d.

| `sparse_text` | baseline, per round | change, per round | change of the median |
|---|---|---|---|
| 1 thread | 1037, 1000, 1015, 1009 | 1278, 1283, 1271, 1274 | +26 % |
| 16 threads | 158, 154, 155, 156 | 162, 162, 166, 163 | +5 % |

Other shapes that changed by more than 4 %, although no shape but `sparse_text` has a text:

| Shape | Threads | baseline | change |
|---|---|---|---|
| `sparse_duplicates` | 1 | 418 | 480 (+15 %) |
| `sparse_duplicates` | 16 | 69 | 73 (+6 %) |
| `dense_orders_three_columns` | 1 | 678 | 591 (-13 %) |

TPC-H with 16 threads, 16 rounds, ratios of the sums paired by round. The control is within its limits, so the run is valid.

| Ratio | median | min | max |
|---|---|---|---|
| change/baseline | 1.0055 | 0.937 | 1.093 |
| copy of the baseline/baseline | 1.0007 | 0.933 | 1.084 |

Compared with the hypothesis:

- `sparse_text` was expected to take 15 to 25 % less time with one thread and 5 to 20 % less with 16. It takes 26 % and 5 % more. This was wrong in the sign.
  The hypothesis counted the read of the row that goes away, but not the cost of the larger tuple. A bucket of 64 bytes holds four tuples of 16 bytes, but only
  two of 32 bytes. In the profile (`raw/profile/`, one thread, four queries per process), the probe and the reading of the rows take 30 % and 25 % of 4.5 s in
  the baseline. With the change, the probe of the wide table alone takes 46 % of 5.6 s. Copying the texts and writing them to the result take another 10 %, and
  the build of the wide table takes longer. The shapes already showed the price of the wide table: `sparse_three_columns` takes 540 ms more than
  `sparse_one_column` with one thread.
- `sparse_text` asks only for `length(s)`, and the length is in the row itself. A query that reads the bytes of long texts was not measured.
- "All other shapes are unchanged" was wrong. `sparse_duplicates` uses the same source code for its probe as before, but GCC no longer inlines it in the same
  way: the profile shows the loop in `visit_candidates` instead of in `ExecuteInternal`, with 23 % more instructions.
- The gain of `dense_orders_three_columns` is not explained. Its shape has no text, the instructions do not change, and the profile of the whole process shows
  only 1 % fewer cycles. It is not counted.
- TPC-H does not change by an amount that these runs can show, as expected.

`dense_three_columns` kept the rows and did not change, as expected.

## Tests

The 15 new queries stay, because they also test the path through the rows. With the change, 316 comparisons with DuckDB ran without a difference and `make daily`
passed 145 of 145 (`raw/build67.log`). With the old code (binary of 552719d), the same 316 comparisons run without a difference (`raw/tests-with-old-code.txt`).
The sanitizers did not run, because the change was rejected.

Raw data: `raw/` (shapes, TPC-H, `evaluation.txt`, scripts, profile). The profile was taken after the decision, to explain it.
