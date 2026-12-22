# E052: collect the join output in a small local buffer

Status: rejected (2026-12-22). Baseline: E051.

## Hypothesis (written with the change, before the measurement)

E051 takes 87 ns per probe where the fastest build of E050 takes 75 ns (8 matches, 7'207'200 tuples). Every appended match
loads and stores the end of the output vector. A local buffer of 512 joined tuples lets the compiler keep its position in
a register, and the join appends whole buffers to the vector.

## Result (server, medians of 3 alternating runs)

`e052a` is the change, `e052b` additionally asks the compiler to inline every call in the join. `e052b` differs from
`e052a` by less than 2 %. Change from E051 to `e052a`:

| Hit rate | 720'720 tuples, 1 / 8 matches | 7'207'200 tuples, 1 / 8 matches |
|---|---|---|
| 0 | +5 % / +8 % | +5 % / +8 % |
| 0.05 | +4 % / +3 % | +8 % / +7 % |
| 0.1 | +5 % / -2 % | +6 % / +5 % |
| 0.25 | -4 % / -2 % | -3 % / -6 % |
| 0.5 | -3 % / -4 % | -3 % / -9 % |
| 1 | -6 % / -6 % | -6 % / -13 % |

With 8 matches per key and hit rate 1, the join reaches the 76 ns of E050. The gains and the losses cancel out over all
cases, and the change adds a class, so it is rejected. It is an option for joins with many matches. `candidate.diff` holds
the code.
