# E072: buckets of one cache line for unique, sparse keys

Status: kept (2026-12-25). The expectation was written before the implementation.

## Question

With keys that are spread over 64 bits, 51 % of the CPU time of the join is the probe (8 million build rows, 32 million probe rows, 16
threads). Every match reads two places in main memory: the directory and the tuple. Can a table with one access be faster?

## Change

This deviates from Birler et al. The table is an array of buckets of 64 bytes, one cache line, which hold the tuples themselves: four of 16
bytes or two of 32 bytes. A full bucket continues in the next one of the same partition. Empty places hold a key that does not occur
in the build side, namely one next to the end of the key range. The table is used only if no key occurs twice: the build
notices a duplicate when it inserts it, and then builds the unchained table instead, whose contiguous ranges are better for duplicates.

Bucketized open addressing is standard; one source is Ross, "Efficient Hash Probes on Modern Processors", ICDE 2007.

## Hypothesis

- Sparse unique keys, one and three columns, 16 threads: at least 15 % less time than with the unchained table, and less than with
  DuckDB's join.
- Ten percent matching keys: within 5 %, because the directory of the unchained table also costs one access there.
- Sparse duplicates: at most 5 % slower, because the build stops at the first duplicate.

## Result (`raw/`, 16 threads, 1 round with 3 repetitions, medians in ms; "before" is the version of E071)

| Query | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|
| sparse unique keys, one column | 162 | 150 | 94 | -42 % |
| sparse unique keys, one column with one NULL | 160 | 153 | 98 | -39 % |
| sparse unique keys, three columns | 194 | 197 | 145 | -25 % |
| sparse unique keys, text | 198 | 218 | 163 | -18 % |
| sparse unique keys, 10 % of the probe rows match | 142 | 114 | 106 | -25 % |
| sparse duplicates | 98 | 74 | 72 | -27 % |

- Confirmed: 37 and 26 % less time with one and three columns; no loss with few matches or with duplicates. DuckDB's join is slower in
  all ten queries of `run_shapes.sh`.
- The TPC-H queries at scale factor 10 with 16 threads do not change (-0.3 % against E069), because most of their keys use the dense table.
