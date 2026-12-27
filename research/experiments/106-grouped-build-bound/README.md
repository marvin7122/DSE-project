# E106: grouped dense build without counters that all threads add to (idea 63), bound first

Status: closed, a stop by the rule. Question, method and rule were written before the first timing.

## Question

The grouped dense build counts the tuples of every key with an atomic addition into one array for all threads. How much faster would `dense_duplicates` and
`dense_skewed` be if the counting cost no more than a plain addition?

## Method

- Throwaway `count`, never committed as source: in the first build of a process the source is unchanged and the counts are kept. In every later build the counting
  loop adds plainly (the counts are then wrong) and the kept counts are copied over the array before the next step. Plain wrong counts alone would let the scatter step
  write outside of its memory. The first execution of a process is not timed. The copy is extra work of one thread, so the bound is slightly too low.
- The scatter step is unchanged; only the counting loop loses its atomic additions.
- Binaries: `packed4` (the source before E104, which did not change the dense build), a copy of it as control, and `count`, built from the same source.
- Shapes `dense_duplicates` and `dense_skewed`, 16 threads and 1 thread (with 1 thread the counting is already plain, so no difference is expected).
- 6 rounds, order rotated, the build lock held for one round. Per process 1 execution to warm up and 30 timed ones. The timer counts whole milliseconds, so the
  value of a round is the mean of the 30 executions, and the value of a binary the median of the 6 rounds.

## Rule (fixed before the first timing)

A real design follows only if one of the two shapes is at least 8 % faster with 16 threads in `count` (median) and the difference to the control is larger than the
spread of the control's rounds (largest minus smallest round). Otherwise the idea is closed as a stop by this rule; that is not a proof that no design can gain.

## Results

`raw/evaluation.txt`, `raw/results/`; median of the 6 rounds in ms, the difference to `packed4`, smallest and largest round.

| Shape | Threads | `packed4` | control | `count` |
|---|---|---|---|---|
| `dense_duplicates` | 16 | 46.03 (44.13 to 48.70) | 44.75, -2.8 % (43.97 to 46.10) | 45.30, -1.6 % (42.67 to 47.63) |
| `dense_skewed` | 16 | 41.32 (40.43 to 43.17) | 41.28, -0.1 % (40.10 to 42.60) | 41.15, -0.4 % (40.23 to 43.47) |
| `dense_duplicates` | 1 | 300.43 (299.50 to 301.30) | 298.80, -0.5 % | 298.70, -0.6 % |
| `dense_skewed` | 1 | 255.00 (254.53 to 255.83) | 255.75, +0.3 % | 255.73, +0.3 % |

Neither shape is near 8 %, and on `dense_duplicates` the difference is smaller than that of the control.

## The throwaway did what it should

`raw/verify.sh`, `raw/verify.txt`: samples of user-space cycles of `dense_duplicates` with 16 threads, 40 executions, counting loop only.

| Binary | Counting loop, share of all samples | at the locked addition | at the plain addition |
|---|---|---|---|
| `packed4` | 6.8 % | 73.9 % of the loop | 0.0 % |
| `count` | 5.6 % | 1.9 % of the loop (the first execution) | 87.7 % of the loop |

The plain addition costs most of what the locked one cost: the loop waits for the counters, which the lock prefix does not explain. The whole loop has less than
7 % of the samples, so even a counting step that costs nothing would hardly reach the rule.

## Decision

No real design. This is a stop by the rule, not a proof: a design that changes the access to the counters itself (for example by partitioning the keys) is not
bounded by this throwaway, though the share of the loop limits what the counting step alone can give.
