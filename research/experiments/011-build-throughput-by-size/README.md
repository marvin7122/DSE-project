# E011: build throughput by table size

Question: E007 does not reproduce Figure 12 of Birler et al.; the chained build is faster there at 1 to 8 threads. The
paper does not state the table size of Figure 12. Does the size decide which build is faster?

Hypothesis, written before the measurement: yes. With 720'720 tuples the directory of the chained table takes 8 MiB and
fits into one L3 cache (32 MiB), so linking a tuple into a random bucket is cheap. With ten and a hundred times as many
tuples the directory takes 64 MiB and 1 GiB, every link misses the cache, and the unchained build, whose partitions fit
into the cache, becomes faster at 8 threads.

Method: `build_throughput_bench` at commit 5864a4e, no code change, with 720'720, 7'207'200 and 72'072'000 tuples. The
throughput of the unchained table is the one of its best partition count.

The hypothesis is wrong if the chained build is still faster at 8 threads with 72'072'000 tuples.

## Result

Throughput in GB/s (`build_throughput_<tuples>.csv`; medians of 21, 7 and 3 builds):

| Tuples     | Table     | 1   | 2   | 4    | 8    | 16   | 32   |
|------------|-----------|-----|-----|------|------|------|------|
| 720'720    | Chained   | 4.1 | 8.0 | 12.3 | 17.8 | 10.6 | 10.5 |
| 720'720    | Unchained | 3.6 | 6.6 | 9.9  | 12.8 | 11.5 | 10.6 |
| 7'207'200  | Chained   | 2.0 | 3.2 | 4.6  | 5.8  | 6.3  | 6.3  |
| 7'207'200  | Unchained | 2.8 | 4.7 | 6.4  | 7.5  | 7.5  | 7.5  |
| 72'072'000 | Chained   | 1.7 | 2.7 | 3.9  | 4.7  | 3.2  | 3.5  |
| 72'072'000 | Unchained | 2.4 | 3.7 | 4.6  | 4.8  | 4.5  | 3.2  |

The size decides which build is faster. With 7'207'200 tuples the result has the shape of Figure 12: the unchained
build is faster and reaches its peak at 8 threads, while the chained build still gains from more threads. One
difference remains: the paper's chained build reaches the same peak with 32 threads, ours stays 16 % below it.

With 72'072'000 tuples the unchained build leads clearly up to 4 threads, but at 8 threads only by 2 %, which is too
little to count with three builds. There the hypothesis is not refuted, but not supported either.

Not shown: that cache misses in the directory are the cause. The sizes fit the explanation, but no counter was read.
