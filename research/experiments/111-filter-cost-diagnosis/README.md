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

## Result: the compiler's output for the probe, not the filter

6 rounds and 3 counting processes, all complete (5,292 and 420 rows); control within 2.5 ms in every case. `raw/results/`, `raw/result.txt`.

Times in ms, 1 thread. "Filter writes" is the build time of C minus `neither`, "probe code" the probe time of `neither` minus the baseline, both from the
timer builds; "choice" is C minus `built`, from the builds without timers. The columns come from different binaries, each value is a difference
of medians, and they do not add up exactly to the gap (`sparse_one_column`: 4.0 + 102 + 2.0 against +104).

| case | baseline | C minus baseline, layout 1 | same, median of 3 layouts | filter writes | probe code | choice | cause of the probe code |
|---|---|---|---|---|---|---|---|
| `sparse_one_column` | 511.5 | +104 | +103 | 4.0 | +102 | +2.0 | loop |
| `sparse_one_null` | 520.0 | +103 | +104 | 4.5 | +102 | +0.5 | loop |
| `sparse_text` | 974.5 | +103 | +104 | 4.0 | +105 | -11.5 | loop |
| `dense_duplicates` | 302.0 | +29 | +29 | 0.1 | +28 | 0.0 | `emplace_back` |
| `dense_skewed` | 257.5 | +29 | +28 | 0.2 | +28 | -2.5 | `emplace_back` |
| `sparse_three_columns` | 1079.0 | -26 | -26 | 2.9 | -28 | +0.5 | not examined |
| `synthetic_8m` | 592.3 | -6 | -6 | 3.8 | -7 | +1.6 | not examined |

- **Layout** explains nothing: the median over three layouts differs from layout 1 by at most 1 ms. The expectation that it is all of the dense cases' and
  half of the sparse cases' gap was **wrong**.
- **Memory** explains nothing: cache misses and dTLB load misses of C, `built` and `neither` are within 1 % (cache) and 5 % (dTLB, either sign) of the
  baseline, page faults within 1 %.
- **Choosing the path** explains nothing (`built` against C; `sparse_text` scatters more than the other cases).
- **The re-check** does not exist.
- **Writing the filters** costs about 4 ms for 8,000,000 tuples (0.5 ns per tuple), below the expected 5 to 20 ms.
- **The probe code** is the whole loss, also with the filter neither built nor tested: instructions rise by 540 to 570 million in the three sparse cases
  and by 200 million in the dense ones.

### The two causes (examined after the timing: `raw/symbols.sh`, `raw/byvalue.sh`)

1. **Sparse cases: the output lists of the probe loop are passed by reference.** C moved the loop into `find_in_every_bucket`, which takes
   `const std::array<std::span<std::uint64_t>, kValueCount>& matched_values`; before, the loop used a local copy. `neither` with this one parameter passed
   by value again executes 4,727, 4,961 and 8,227 million instructions against the baseline's 4,758, 4,991 and 8,258 (`neither`: 5,303, 5,536, 8,803) and
   takes 870, 877 and 1,456 ms of task clock against 883, 887 and 1,466 (`neither`: 981, 989, 1,571). The likely reason is that the compiler can no longer
   rule out that a written value changes the lists, and reloads them for every key.
2. **Dense cases: `std::vector<ProbeTuple>::emplace_back` is no longer inlined.** These cases do not run any changed code. In C's binaries, in all three
   layouts, the function exists out of line, in the baseline's it does not; it holds 8 % of the samples, about 175 million cycles, which is the gap. The
   likely reason is that the second probe loop, instantiated for every tuple type and key getter, uses up what GCC allows the translation unit of
   `probe_chunk` to grow by inlining. This was not tested.

### What a design has to avoid

- Changing the machine code of the loop that searches every bucket: keep its state local (lists by value), do not route it through a helper that takes them
  by reference.
- Adding instantiations to the translation unit of the join operator. The filtered probe has to stay out of line, or `emplace_back` out of that loop
  (reserve and write by index). Neither was tried.
- Instruction counts find both faults, need one execution and do not depend on the load. A design can be checked with them before any timing.

### Would building the filter only when the first chunks miss be enough?

**No.** It removes the filter writes: about 4 ms of the 103 ms in the sparse cases, and nothing of the 29 ms in the dense cases, which build no filter. Both causes are compiled into the binary whether a filter exists or not. Without them, the
measured cost of building the filters in the build is 4 ms on queries of 510 to 1,080 ms (0.4 to 0.8 %) and up to 1.5 % of peak memory (E108).

A pass of its own over the finished buckets was **not measured**. Bounds from these numbers, 1 thread, 8,000,000 tuples: at least the 4 ms the writes add
inside the build; about at most `build_partition` as a whole, which has 3 % of the samples (about 120 million cycles, roughly 22 ms at 5.3 GHz; the clock
was not measured), because the pass reads the buckets in order and hashes each tuple once but scatters nothing into them. For scale, on the 8,053,064
narrow build the filter saved 313 ms where no row matches and 100 ms where half do (E108, second series).

Expected against measured, the rest: `built` within the control of C, yes except `sparse_text`; cache and TLB misses of `built` against `neither` less than
3 % apart, cache yes, dTLB yes except for single cases by up to 3.5 %.
