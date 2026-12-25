# E071: find the key range while the build side is collected

Status: kept (2026-12-25). The expectation was written before the implementation.

## Question

E070 made the join with orders and three columns 26 % slower, because the build reads the larger tuples three times. One of these passes
only finds the smallest and the largest key (8 % of the CPU time with 32-byte tuples, 16 threads). Can the threads find them while they
collect the tuples, when the keys are in the cache anyway?

## Hypothesis

With 16 threads, dense keys with three columns from orders take at least 8 % less time than in E070, and lineitem with orders and one
column at least 4 % less. No query gets slower.

## Result (`raw/`, 16 threads, medians in ms)

Dense keys with three columns from orders: 102 ms against 107 ms in E070 (-5 %; expected at least -8 %, so refuted). Before E070 it was 88 ms.
The other queries change by at most 3 ms except dense duplicates (46 to 50 ms, not seen again in E072: 46 ms). The join of lineitem with orders and
one column was not measured for this step alone. The change also removes code, so it stays.
