# E032: input order of the build side

Status: answered (2026-12-22). The sections up to "Method" were written before any measurement. No table code changes.

Question: every generator so far shuffles the build side. Tuples that come from a scan of a real table are often
sorted or clustered by the join key. How much of the gap between the chained and the unchained table comes from the
arrival order, and does a very frequent key create one partition that holds up the parallel build?

## Variables

- Order: `shuffled` (as before), `sorted_by_key`, `grouped_by_key` (equal keys adjacent, the keys in random order).
- Key distribution: every key once, every key 8 times, Zipfian (exponent 0.99, mean multiplicity 8), and one key that
  holds 10 % of all tuples. The three orders of one distribution hold exactly the same tuples.
- Build: chained, unchained and Robin Hood with one thread; chained and unchained with 8 threads.
- Probe: every probe finds a partner, chosen uniformly among the distinct keys, in random order.

## Expectations

1. Every key once: the order changes no build and no probe by more than 5 %. The keys are SplitMix64 values and the
   slot is a CRC hash of the key, so sorted keys still arrive in a random slot order. This is the control.
2. Every key 8 times, sorted or grouped: the chained probe becomes much faster (more than 20 %), because the tuples of
   one chain lie next to each other. The unchained probe does not change, because the build always stores the tuples of
   a slot contiguously. The gap between both tables therefore shrinks.
3. The same input makes all single-threaded builds faster, because 8 successive tuples go to the same slot.
4. One key with 10 % of the tuples: the largest partition holds at least 10 % of all tuples, against 1/256 on average.
   Only one worker can build that partition, so the unchained parallel build gets slower than with unique keys. The
   chained parallel build has no partitions and suffers instead from contention on one chain head.

## Limit

Sorted input here means sorted random-looking keys. Sorted dense integers, as in TPC-H, are covered by E033.

## Method

`bench/input_order_bench`, 3 runs with 720'720 tuples (256 partitions) and 3 with 7'207'200 tuples (1'024 partitions),
queued through `research/experiments/030-final-figures-after-e029/run_queue.sh`.

## Result (server, medians, single-threaded builds if not stated otherwise)

Raw data: `../037-single-crc-hash/realistic/before/input_order_bench_*`; code state before E037; 5 runs with 720'720 and 3
runs with 7'207'200 tuples. Robin Hood is skipped if a key has more than 10'000 tuples (see E031).

1. Confirmed for probes and single-threaded builds: with unique keys, the order changes them by less than 5 %. The builds
   with 8 threads and 720'720 tuples vary by up to 9 %.
2. Confirmed: with 8 tuples per key, sorted input lowers the chained probe from 39.4 to 26.3 ns, and from 235.8 to 104.0 ns
   with 7'207'200 tuples. The unchained probe stays at 11.0 and 73.7 ns. More than half of the gap with 7'207'200 tuples
   comes from the arrival order, but the unchained table still probes 1.4 times faster on sorted input.
3. Partly refuted: with 7'207'200 tuples and 8 tuples per key, sorted input makes all builds faster (chained 11.3 to 8.6,
   unchained 10.9 to 9.4, Robin Hood 70.1 to 23.1 ns per tuple). With 720'720 tuples, the chained build gets slower (4.6 to
   7.9 ns) and the unchained build as well (7.6 to 8.1 ns).
4. Refuted for the unchained table: with one key that holds 10 % of the tuples, the build with 8 threads takes 3.7 instead
   of 3.6 ns per tuple. The large partition is smaller than the equal share of one of 8 workers (12.5 %), so it does not
   have to delay the others. The chained build gets slower on small tables (2.0 to 3.0 ns), as expected.
