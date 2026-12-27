# E106: grouped dense build without counters that all threads add to (idea 63), bound first

Status: in progress. Question, method and rule were written before the first timing.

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
