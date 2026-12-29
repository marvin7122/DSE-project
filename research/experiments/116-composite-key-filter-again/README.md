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
