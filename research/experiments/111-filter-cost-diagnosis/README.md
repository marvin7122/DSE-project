# E111: what variant C of E108 costs when all probe rows match

Status: diagnosis only, no design, no kept code. The question and the expectations were committed before the first time measurement.

## Question

In E108 the adaptive filter took 1.039 of the baseline's time on the cases with 100 % matching at 1 thread. Where does the time come from? Candidates:
writing the filters during the build; the longer probe code, also while the filter is off; the periodic re-check; where the code lies in the binary (E104);
more cache and TLB misses in the build.

The periodic re-check does not exist: C was built without it, because the share of misses is known after either path (E108). There is no variant for it.

## Cases

1 thread. The five cases of E108's second series that were over the limit of 1.05, with their times there (baseline, and C minus baseline):
`sparse_one_column` (512 ms, +102), `sparse_one_null` (522, +102), `sparse_text` (972, +115), `dense_duplicates` (305, +28), `dense_skewed` (258, +29).
Two cases that were not: `sparse_three_columns` (1085, -31) and the 8,053,064 narrow build of two key columns with all rows matching (596, -7;
`synthetic_8m`). The dense shapes use the dense table, so they build no filter and do not run the changed probe code.

## Binaries

All from E108's source copies, so that the numbers explain E108's; `origin/main` has moved since (E104, E106).

| binary | what it is |
|---|---|
| `packed4`, `e108-control` | baseline, and the same source built again |
| `e108-adaptive` | C, as measured in E108 |
| `e111-base-l2`, `-l3`, `e111-c-l2`, `-l3` | baseline and C with unused padding before every translation unit of the extension (E104); layout 1 is the plain build |
| `e111-built` | C that builds the filters and never tests them; both probe paths stay in the code |
| `e111-neither` | the same, and the build does not write the filters |
| `e111-t-base`, `-t-c`, `-t-built`, `-t-neither` | the four with timers around `build_table` and `probe_chunk`, for build and probe time apart |

`raw/variants.py` makes the copies, `raw/measure.sh` measures: 6 rounds of all binaries and cases, the order rotated, each round under the build lock. Each
case runs as E108 ran it (a shape alternating with DuckDB's join, 6 executions per process, the first not counted). After the rounds, `perf stat` counts
user-space instructions, cache misses, dTLB load misses and page faults of one execution per process (3 processes) for the baseline, C, `built` and
`neither`.

## The split (fixed before the timing)

Per case, from the medians: C minus baseline in layout 1 (what E108 measured); the same with the median of the three layouts of each (the part that belongs
to the source), their difference being the part of the layout; `built` minus `neither` (writing the filters); `neither` minus baseline (the code without
filter writes); C minus `built` (choosing the path, expected 0); control minus baseline (noise). The timer builds give build and probe time.

## Expected (before the measurement)

- Writing the filters: 5 to 20 ms for a build of 8,000,000 tuples (0.6 to 2.5 ns per tuple) in the sparse cases and `synthetic_8m`; 0 in the dense cases.
  It is therefore far from the 100 ms of the sparse shapes.
- Dense cases: all of the +28 ms is layout; the median over 3 layouts is within 1.5 % of the baseline.
- Sparse cases over the limit: at least half of the +100 ms is layout. What remains is probe time, not build time: at most 25 ms.
- `built` against C: within the control's difference.
- Cache and TLB misses of `built` against `neither`: less than 3 % more.

The expectation about layout is wrong if the median over the layouts keeps more than half of the gap. Then the probe code costs it, and a design would have
to leave the matching path's machine code as it is.
