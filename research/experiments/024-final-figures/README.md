# E024: the figures of the paper with the final code

Question: what do Figures 3, 5, 7 and 12 look like after all kept experiments, and how much did the build gain since E011?

Method: `run_figures.sh` builds commit 5864a4e (the state of E011) and the current commit on the server.

- Figure 12 (`build_throughput_bench`, unchanged since E011): both commits alternately, 3 runs each, with 720'720,
  7'207'200 and 72'072'000 tuples and the repetitions of E011 (21, 7 and 3). Per run, the unchained build counts with its
  best partition count. Then the median of the 3 runs.
- Figures 3, 5 and 7: the current commit only, 3 runs, pinned to core 2, with huge pages for all tables as in E010.

This is a report, not an experiment with a keep-or-revert decision.

Expectations, written before the measurement:

1. Unchained build, 72'072'000 tuples, 8 threads: more than the 4.8 GB/s of E011, because of the streaming stores (E021).
2. Unchained build, 720'720 tuples: one thread faster (larger chunks, prefetching), 8 threads slightly slower (E022).
3. The chained build does not change.
4. Figures 3 and 5: the same as in E013.

## Result

Figure 12, throughput of the unchained build in GB/s, E011 state / current state (medians of 3 runs):

| Tuples     | 1 thread           | 2                  | 4                  | 8                  | 16                 | 32                |
|------------|--------------------|--------------------|--------------------|--------------------|--------------------|-------------------|
| 720'720    | 3.74 / 4.11 (+10 %) | 6.49 / 6.95 (+7 %) | 9.91 / 9.80 (-1 %) | 12.61 / 12.51 (-1 %) | 11.43 / 11.96 (+5 %) | 10.88 / 10.90 (0 %) |
| 7'207'200  | 2.84 / 2.47 (-13 %) | 4.74 / 4.43 (-7 %) | 6.40 / 6.86 (+7 %) | 7.56 / 8.77 (+16 %) | 7.54 / 8.74 (+16 %) | 7.54 / 8.59 (+14 %) |
| 72'072'000 | 2.41 / 2.06 (-15 %) | 3.74 / 3.54 (-5 %) | 4.65 / 5.12 (+10 %) | 4.73 / 4.95 (+5 %) | 4.53 / 4.87 (+8 %) | 3.16 / 3.32 (+5 %) |

1. Confirmed: 4.95 instead of 4.73 GB/s. The gain is largest with 7'207'200 tuples.
2. Confirmed for one thread. With 8 threads the runs of both states overlap.
3. Mostly confirmed: the chained build stays within 3 %, except for 720'720 tuples with one thread (-4 %).
4. Confirmed for the chained and the unchained table (Figure 3: within 5 %, Figure 5: within 6 %). The Robin Hood table
   is up to 11 % faster in Figure 3 than in E013. The cause was not examined.

Figure 7 is identical to E010.

**A slowdown that the KPIs did not show:** large builds with 1 and 2 threads lost 5 to 15 %. No KPI covers them:
`build_parallel8_large` has 8 threads, and the single-threaded KPIs have 720'720 tuples. The streaming stores of E021 are
the likely cause, because they are used for large builds only, and one thread does not fill the memory bandwidth. This
is not tested: backlog item E028.
