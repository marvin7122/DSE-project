# E070: two or three build columns in the tuple of the DuckDB extension

Status: kept, because E072 needs it; alone it is no clear gain (2026-12-25). The expectation was written before the implementation.

## Question

With keys that are spread over 64 bits and three build columns in the output, the extension takes 215 ms and DuckDB's join 192 ms (16
threads, first run of `run_shapes.sh`). The table refers to rows, so every match reads the directory, the tuple and the row; DuckDB's
directory refers to the row directly. Do the columns in the tuple remove this difference?

## Change

If the output has two or three build columns besides the key, and each has at most 8 bytes, the build tuple has 32 bytes, the size in the
paper, and holds all values. The dense table of E067 stores the values of a key next to each other. The join stores no rows then.

## Hypothesis

- Sparse keys with three columns: at least 15 % less time than before, and less than with DuckDB's join.
- Dense keys with three columns (orders): at least 10 % less time than before.
- The sum of the TPC-H queries falls by 1 to 3 %.

## Result (`raw/`, 16 threads, 2 rounds, medians in ms)

| Query | DuckDB's join | Before (E069) | Now |
|---|---|---|---|
| sparse keys, three columns | 195 | 214 | 202 |
| dense keys (part), three columns | 228 | 131 | 132 |
| dense keys (orders), three columns | 204 | 83 | 104 |
| sparse keys, one column (unchanged code path) | 162 | 144 | 148 |

- Refuted: sparse keys with three columns gain only 5 % and stay behind DuckDB's join. Dense keys do not gain; with orders, the join takes 26 %
  longer.
- Reason, from `perf` (16 threads): the build of the dense table reads the larger tuples three times, and 15 % of the CPU time is in the kernel
  (one address without a symbol; probably page faults of the new memory). For sparse keys, the probe takes half of the time.
- The change stays, because with the buckets of E072 the values in the tuple make the join with three columns 26 % faster.
- The TPC-H sum was not measured for this step alone.
