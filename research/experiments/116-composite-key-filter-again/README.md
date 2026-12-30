# E116: the query 4 difference of E114, then the filter per key column again

E114 stays rejected. This experiment first asks where its query 4 difference with 16 threads came from (part A, a
diagnosis without a verdict). Part B, a new judged measurement with the same source, waits for the shared per-query gate
of E117; its rules are committed here before its first timing.

## Part A: the change does not slow query 4

Binaries of E114, nothing rebuilt: three code layouts of the old source (`packed6`, `e114-base2`, `e114-base3`), three
of the new one (`e114-f1` to `f3`), and `packed6-control`, a copy of `packed6`. The extension source of main is
identical to the old one.

**Time** (`ab.py`, `q4.csv`, `q4.txt`): 16 threads, `pin_threads = 'on'`, starts in rotating order, 50 executions per
start after one cold execution, a value is the median of the per-start medians. 74 rounds; 100 were planned, and the run
stopped when other processes kept computing through 20 repeats of one start.

| | new / old | 95 % interval (bootstrap over rounds) | largest / smallest old layout | new layout |
|---|---|---|---|---|
| time | 0.996 | 0.982 to 1.009 | 1.005 | 1.009 |
| user cycles | 1.002 | 0.986 to 1.009 | 1.012 | 1.002 |
| user instructions | 1.000 | 0.999 to 1.000 | 1.000 | 1.001 |

The same binary twice gives 1.003. Cold execution, process start, kernel cycles and context switches show no difference
either.

**Plan and filters** (`plans.py`, `plans-16.txt`, `plan-tpch4-16.json`): `EXPLAIN (ANALYZE, FORMAT json)` without the
times is literally the same in all seven binaries, pushed filters included, in all 40 starts of each. In the source, a
join with one key column takes the same path with the same threshold as before. The time per operator differs between
new layouts about as much as between old ones.

**What this shows.** The 1.037 (judged) and 1.067 (repeat) of E114 are not reproduced, and a slowdown of more than 1 %
is outside the interval. Nothing is left to attribute to code layout: the old and the new layouts each spread by less
than 1 %. Not shown: what the difference in E114 came from in detail (its data cannot separate 3 % from noise), and
E114's alternation with the unchained join switched off was not repeated.

## Spread between starts with 16 threads

One process start of query 4 (about 29 ms) is a poor sample:

- Single executions within one start have a standard deviation of about 11 %, in phases of several executions.
- The per-start median has a standard deviation of 3.6 to 7.4 % between starts.
- It follows the start's cycles (r = 0.96), context switches and page faults, not the clock (5.03 GHz throughout).
- No setting clearly removes it (`spread.py`, `spread.txt`; 12 starts per setting, so differences of this size are
  chance): pinned threads, memory kept by the allocator, address randomisation off, one thread per core. All threads on
  one L3 half is 31 % slower.
- Other processes computed during starts although the build lock was held; starts with more than 150 ms of foreign CPU
  time were repeated (166 repeats for 518 starts in `q4.csv`). One source is our own polling: E117 found that every new
  ssh login runs the server's login scripts, some hundred milliseconds of CPU, and during this run a waiter logged in
  once a minute. How many of the repeats it caused was not measured. Since then all calls share one connection.

With 56 to 74 rounds the half width of the interval of new against old was about 1.4 %; 1 % needs about 110 to 140
rounds.

## Part B: rules, fixed before timing

The source is E114's (63a6db9, tests ce3e976), byte-identical on this branch. All data is measured afresh; nothing
measured in E114 or in part A enters the verdict. Queries are judged with the per-query gate of E117 (tool c909a5c, rules
in `research/PROTOCOL.md`, "Per-query gate"), with its plan `plan-gate.csv`: at least 20 rounds, and a query without a
verdict gets more rounds until its interval is narrow enough, at most 100 (1 thread) or 400 (16 threads).

Binaries: the baseline `packed6` (the extension source of main) against the three code layouts of the new source
(`e114-f1` to `f3`), which take turns. For the shapes and the memory also the three layouts of the old source
(`packed6`, `e114-base2`, `e114-base3`). If main's source changes before the first timing, the branch is rebased, all
six layouts are built again from the new main, and the checks of rule 6 are repeated.

1. Queries 9 and 20: each at least 5 % faster than `packed6` with 1 thread, and not slower with 16, by the gate's
   estimate (the 20 % trimmed mean of the paired ratios per layout, averaged over the layouts).
2. Every TPC-H query passes the gate at both thread counts: at most 2 % (1 thread) or 3 % (16 threads) slower than
   `packed6`, and a verdict. No exception for any query.
3. TPC-H total at most 1.00 of `packed6` with both thread counts: per layout the median over the complete rounds of the
   ratio of the summed query times, then the median of the layouts.
4. No shape more than 1.5 % (1 thread) or 3 % (16 threads) slower: median of the three new layouts against the median of
   the three old ones. A layout's change is the 20 % trimmed mean of the paired ratios to `packed6`. The ten shapes of
   `run_shapes.sh`, in rounds that start all six binaries next to each other: 12 rounds with 1 thread (2 counted
   executions per start), 30 with 16 (10), disturbed starts repeated as in the gate.
5. Peak memory of queries 9 and 20 at most 4 % higher than with the old source: median of three runs per layout and
   thread count, each new layout against the old one with the same padding.
6. Correctness: the checks of E114 (ASan with UBSan, TSan, daily gate, linter) count if the source is byte-identical;
   otherwise all are repeated.

All hold: the change is kept. Otherwise it is rejected. No rule, plan or verdict changes after the timing.

### Amendment before the timing: the baseline includes E115

E115's source (f6dace4) was kept after the rules above were committed. Before the first timing:

- The source under test is f6dace4 with E114's two commits on top (dd28a71, 841cb21).
- The baseline is `packed7`, built from f6dace4, with the control `packed7-control` (a copy) and the layouts
  `e116-base2` and `e116-base3`. It takes the place of `packed6`, `e114-base2` and `e114-base3` in the rules. The new
  layouts are `e116-f1` to `f3`.
- Every limit stays the same. The gate's plan `plan-gate.csv` was calibrated on `packed6`; it is kept, and the rule for
  more rounds covers differences.
- E114's checks do not count, because the code that the source runs with changed: the comparisons of the extension under
  ASan with UBSan and under TSan are run again on the combined source, before the verdict is final.

## Part B: results

**Verdict: kept. All six rules hold.**

| Rule | Measured | Verdict |
|---|---|---|
| 1 | query 9: -21.6 % (1 thread), -13.1 % (16); query 20: -23.8 % and -15.0 % | holds |
| 2 | 0 objections in 44 verdicts; query 4 -0.01 % and +0.47 %, query 5 +0.19 % and -0.57 % | holds |
| 3 | TPC-H total 0.966 (1 thread), 0.978 (16) | holds |
| 4 | largest shape ratio, new against old layouts: 1.004 (`dense_skewed`, 1 thread), 1.005 (`sparse_duplicates`, 16) | holds |
| 5 | peak memory of queries 9 and 20 at most 1.0012 | holds |
| 6 | on the combined source: ASan with UBSan 410 ok, 0 failures; TSan 410 ok, 0 reports, the control with a removed lock 50; daily gate 156 of 156; `make lint` exit 0 | holds |

`make lint` does not cover `duckdb_extension/`, so clang-tidy also ran on `scan_filters.cpp` and both join operators,
for f6dace4 and for the combined source: no finding in either (a planted violation is reported).

On `main` the commits have other hashes, because they were moved onto the published history: 8fef2af (dd28a71) and
72bf78b (841cb21), and d58a0bf for f6dace4.

E114's verdict stays: it compared with a control under its own committed rule. The gate pairs each start of a candidate
with a start of the baseline next to it and says what it can resolve; with it query 4 is within its limit.

`part-b/`: the gate's times, cycles, plan and discarded starts for TPC-H and the shapes, `judge-tpch.txt`, the
summaries, `rules.py` with its output `rules.txt`, `memory.csv`, and the scripts as run on the build host.
