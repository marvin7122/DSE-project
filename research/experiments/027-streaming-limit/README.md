# E027: from which size on to use streaming stores

Question: since E021, a worker switches to streaming stores once its chunks exceed its share of one L3 cache of 32 MiB.
The limit was never measured. E023 switched later and lost 8.5 % in the large build. Is an earlier switch better?

Method: a sweep of the total limit, `kLevel3CacheBytes`, over 8, 16, 24, 32 (today) and 64 MiB with the KPI benchmark, 5
interleaved runs each. The limit counts whole chunks of 2 MiB per worker, so with 8 workers these are 0, 1, 1, 2 and 4.
(8 MiB means 1 MiB per worker, rounded down to 0.)

Decision, fixed before the measurement: the limit with the lowest `build_parallel8_large` among those for which no other
build KPI is 4 % worse in the sweep gets an A/B comparison (E028), if it beats today's value by at least 1 %. Otherwise the
limit stays.

Expectation: 16 MiB makes `build_parallel8_large` 1 to 3 % faster. 8 MiB makes `build_parallel8` much worse, because its
tuples then leave the cache as in E017.

## Result: the limit of 32 MiB stays

Change of the median against today's 32 MiB (`sweep.csv`, 5 runs per variant):

| Build KPI         | 8 MiB   | 16 MiB  | 24 MiB  | 64 MiB |
|-------------------|---------|---------|---------|--------|
| `parallel8_large` | -5.3 %  | -2.5 %  | -2.4 %  | +5.5 % |
| `parallel8`       | +9.1 %  | +22.7 % | +22.9 % | +0.4 % |
| `parallel16`      | -2.9 %  | +0.9 %  | -0.3 %  | -0.7 % |
| `fresh`           | +28.8 % | +13.0 % | -0.4 %  | -0.3 % |
| `reused`          | +35.5 % | +15.2 % | -0.7 %  | -0.2 % |

- The large build does get faster with an earlier switch, as expected.
- No earlier limit is a candidate: each one makes another build KPI more than 4 % worse. No A/B comparison follows.
- Not expected: for `parallel8`, streaming everything (8 MiB) costs less than switching after one chunk per worker (16 and
  24 MiB). The cause was not examined.

A limit that depends on the size of the input could have both gains. The collector does not know that size: according to
Section 3.3.1 of the paper, the number of tuples is not known beforehand.
