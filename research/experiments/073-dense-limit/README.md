# E073: up to how many possible keys per tuple is the dense table better?

Status: kept, limit 128 (2026-12-25). The expectation was written before the measurement.

## Question

E067 uses the dense table for at most 32 possible keys per tuple. The number was chosen by the size of the bitmap and not measured. In E072,
TPC-H query 3 became slower (45 against 36 ms): its build side has about 41 possible keys per tuple, so it uses the bucket table.

## Hypothesis

A limit of 64 or 128 brings query 3 back to at most 38 ms. No other query gets slower by more than the noise. With 128 possible keys per tuple,
the bitmap takes 32 bytes per tuple, more than the bucket table with 16-byte tuples, so larger limits are not better.

## Result (`raw/`, scale factor 10, 16 threads, 2 rounds, medians in ms)

| Query | DuckDB's join | Limit 32 | 64 | 128 | 256 |
|---|---|---|---|---|---|
| 3 | 47.0 | 39.5 | 39.0 | 35.5 | 34.0 |
| 5 | 46.5 | 35.0 | 37.5 | 37.5 | 35.5 |
| 10 | 98.0 | 71.5 | 72.0 | 72.5 | 73.0 |
| 12 | 35.5 | 30.5 | 31.5 | 33.0 | 35.5 |
| 21 | 87.0 | 97.0 | 94.0 | 90.5 | 92.5 |

- Confirmed for query 3: 35.5 ms with the limit 128. A part of the slowdown in E072 was noise: with the old limit, the query now takes 39.5 ms.
- The differences of the other queries have no clear direction, except for query 12, which gets slower with larger limits (30.5 to 35.5
  ms). The table therefore uses 128 and not 256.
- The binary for this measurement read the limit from an environment variable; this code is not in the repository.

## Also tested: huge pages for the collected tuples

With 16 threads, 15 % of the CPU time of a join with 32-byte tuples was in the kernel (E070). `GLIBC_TUNABLES=glibc.malloc.hugetlb=1` does not
change the time of the join of lineitem with orders and three columns (medians 99 and 100 ms without, 104 and 99 ms with it), so the tuple blocks
keep the ordinary allocation.
