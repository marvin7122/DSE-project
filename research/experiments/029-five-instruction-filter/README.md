# E029: five instructions on the filter path

Question: Birler et al. count five instructions and a branch for the probe filter path (Figures 4 and 6: shift to
the slot, load the entry, shift to the tag, load the tag, `andn`). Our compiled `count_matches` (server release
binary, 32-byte tuples) executes 22 instructions when the filter rejects a key, and the filter segment alone is
8 instructions and a branch (from `shrx` at the slot computation to `jne`):

| Ours | Authors | Why the extra instruction is there |
|---|---|---|
| `shrx`, `shr`, `mov` entry, `mov` tag, `andn`, branch | the same six | — |
| `lea` entry byte offset | — | the compiler materializes `(slot + 1) * 8` in a register because the hit path reuses it for the previous entry |
| `lea` tag table base | — | position-independent code needs the table address in a register; per call, not per probe, only because the probe is not inlined |
| second `andn` | — | the first `andn` result doubles as the zeroed match counter, so a second one must set the branch flags |

Change, two parts, both without changing any result:

1. `for_each_match` computes the slot once, loads its entry once, tests the filter on that entry, and derives the
   tuple range from the same entry and its predecessor. Today the entry is loaded again for the range.
2. `count_matches` and `count_matches_without_filter` move from the source file into the header, next to
   `for_each_match`, so that a benchmark (or a query operator) that calls them in a loop can inline the probe and
   keep the seeds, the mixing constant and the tag table address in registers across probes, as the paper's
   operator does.

Expectations, written before the measurement:

1. In the disassembly of `probe_selectivity_bench` on the server, the filter segment of one inlined probe is
   5 instructions and a branch, and the whole miss path of one loop iteration drops from 22 instructions
   (function body, including `call` and `ret` in the loop) to at most 15.
2. `probe_miss_ns` gets faster or stays the same; the hit probes get faster or stay the same, because the hit path
   loses one entry load. No KPI gets worse under the decision rule of `PROTOCOL.md`.
3. All tests pass, and every probe returns the same match counts as before (the benchmarks exit 1 otherwise).

Method: correctness gate, disassembly comparison on the server, then `run_experiment.sh` with 9 rounds,
reference = the tree with the paper variant, candidate = that tree plus this change.

## Result: kept

`ab.csv`, 9 rounds: `probe_miss_ns` takes 23.4 % less time (2.21 to 1.70 ns), `probe_half_ns` 9.3 % less,
`probe_hit_m1_ns` 6.7 % less, `probe_hit_m8_ns` 3.1 % less. Every build KPI is "same", and none is worse, so
the change is kept under the decision rule.

Instruction counts, from the disassembly of the server release binary before and after:

1. Partly confirmed. The tag table address now sits in a register across probes, so the filter segment drops
   from 8 instructions and a branch to 7 and a branch, and one whole miss iteration of the probe loop drops
   from 26 executed instructions (call, 22 in the function, loop tail) to 20. The remaining two extras over the
   paper's five are the entry-offset `lea`, which the following range loads share, and the second `andn`, whose
   twin result the compiler uses as the zeroed match counter. An optimization barrier on the counter did not
   remove it, because the compiler forwards its zero through the barrier. Only hand-written assembly for the
   whole segment could force five, which trades portability and readability for a static count while the
   measured time already improved by a quarter; that trade was not made.
2. Confirmed and stronger: every probe KPI is "better", none only "same".
3. Confirmed: 72 tests pass on the server, and the benchmarks found no wrong match count.

Note on evidence: the reference of this experiment is the uncommitted paper-variant tree, not a commit, so the
`Perf-Evidence` hook cannot bind this change to a parent commit. The raw runs bind it to the two source trees
by fingerprint instead (`fingerprints.txt`), and the change lands in the same uncommitted state as the paper
variant until both are committed.
