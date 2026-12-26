# E079: compare all keys of a bucket with one instruction

Status: open. The expectation was written before any measurement (2026-12-26).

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
