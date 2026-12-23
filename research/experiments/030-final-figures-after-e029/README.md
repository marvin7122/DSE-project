# E030: final figures and workloads

Status: answered (2026-12-22). Code: commit dd96d2f, and commit e5338a8 for Figure 12.

## Method

`run_final.sh` ran in the reserved slot from 19:49 to 20:26 (Berlin time): the benchmarks of Figures 3, 5, 7 and 12, the
four TPC-H key traces of E033, and `join_bench`, `skew_bench`, `input_order_bench` and `batched_probe_bench` with 720'720
and 7'207'200 build tuples. Three runs each (Figure 7: one), medians, no failures. Probe benchmarks ran on core 2 with
huge pages. `final/` holds the raw data and `environment.txt`.

E041 later made some builds faster. Figure 12 was therefore measured again with commit e5338a8 on 2026-12-23, from 15:57 to
16:07 (`run_figure12.sh`, `final/environment-figure12.txt`). `figure12-before-e041/` holds the earlier runs of this figure. The
other figures still hold, because the probes of the KPIs did not change since dd96d2f (E041, E043, E055).

`before-e037/` and `with-e037/` hold an earlier run of the figures on the same day, before E037 and with it. `run_queue.sh`
is the script of that run.

## Result

| Figure | Unchained | Chained | Robin Hood |
|---|---|---|---|
| 3, 1 match | 7.2 ns | 17.6 ns | 20.3 ns |
| 3, 16 matches | 18.8 ns | 75.8 ns | 59.2 ns |
| 5, no match, with filter | 1.4 ns | 2.4 ns | 18.6 ns (no filter) |
| 5, no match, without filter | 6.5 ns | 11.8 ns | |
| 12, 720'720 tuples, 8 threads | 12.8 GB/s | 17.3 GB/s | |
| 12, 7'207'200 tuples, 8 threads | 8.9 GB/s | 5.9 GB/s | |
| 12, 72'072'000 tuples, 8 threads | 5.4 GB/s | 4.8 GB/s | |

- Figure 5: the unchained probe with filter is now faster than without it at every hit rate.
- Figure 7: 0.67 % false positives at load factor 0.69; the model predicts 0.63 %.
- Figure 12: with 720'720 tuples, the chained build is faster up to 8 threads. With 72'072'000 tuples and 32 threads, it is
  faster as well (3.5 against 3.2 GB/s).
- TPC-H: the unchained table is the fastest table for all four joins; for orders-lineitem only by 1 % over the chained one.

`cd report && python3 make_figure_data.py ../research/experiments/030-final-figures-after-e029/final` writes the data of
the figures in the report.
