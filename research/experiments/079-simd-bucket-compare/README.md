# E079: compare all keys of a bucket with one instruction

Status: kept (2026-12-26). The expectation was written before the measurement.

## Question

A probe of the bucket table (E072) compares the key with the four keys of a bucket. Does explicit SIMD code make the probe faster?

## Observation before the change

GCC does not use SIMD for the loop in `find_places`, also not with `-O3 -march=x86-64-v4`: it unrolls the loop to four scalar comparisons, about
20 instructions. This is one reason why compiling for AVX-512 brought nothing (E075).

## Change

For tuples of 16 bytes, `find_places` loads the bucket as two vectors of 32 bytes, compares both with the key, and moves the four results of the
keys into one mask (AVX2, which the extension requires anyway). Tuples of 32 bytes have two places per bucket and keep the scalar code.

Source: Ross, "Efficient Hash Probes on Modern Processors", ICDE 2007, which compares the keys of a bucket with SIMD instructions.

## Hypothesis

- Sparse unique keys with one build column: 0 to 5 % less time. The probe waits for main memory, and the comparison overlaps with these waits.
- Dense keys, duplicates, three build columns and TPC-H: unchanged, because they do not run this code or spend little time in it (our joins take 3 %
  of the CPU time in TPC-H).
- If the first row gains less than the variation between runs, the change is rejected, because the scalar code is simpler.

## Result

Scale factor 10 data, time of the whole query in ms (median; 5 rounds with 16 threads, 2 rounds with one thread). "Before" is E078.

| Join | 1 thread: DuckDB | before | after | change | 16 threads: DuckDB | before | after | change |
|---|---|---|---|---|---|---|---|---|
| sparse unique keys, one column | 1550 | 710 | 540 | -24 % | 162 | 95 | 88 | -7 % |
| the same with NULL | 1531 | 698 | 528 | -24 % | 162 | 98 | 91 | -7 % |
| 10 % of the probes match | 1340 | 788 | 656 | -17 % | 146 | 106 | 98 | -8 % |
| text column | 1922 | 1159 | 958 | -17 % | 197 | 163 | 156 | -4 % |
| three columns (scalar code) | 1874 | 1119 | 1116 | 0 % | 195 | 150 | 150 | 0 % |

- The five other shapes do not run this code and change by -3 to +2 %. The 22 TPC-H queries take 1020 instead of 1025 ms, which is within the
  variation; single queries of 11 to 40 ms change by up to 6 ms in both directions, also those without a join.
- The gain is about five times the expected one with one thread. The expectation assumed that the comparison is hidden behind the waits for main
  memory. A possible reason is that fewer instructions per probe let the processor start more probes, and so more memory accesses, at the same time; with 16
  threads, the memory is shared and the gain is smaller. This was not measured with hardware counters.
- Tests: 194 comparisons with DuckDB's results without a difference, `make daily` 145 of 145.

Raw data: `raw/`.
