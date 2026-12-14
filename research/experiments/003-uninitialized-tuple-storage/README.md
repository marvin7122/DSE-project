# E003: tuple storage without zero-initialization

Hypothesis: both build KPIs drop by 5 to 10 %; the probe KPIs stay the same. (E001a of the first loop showed
9.8 % at ten times this table size.)

Mechanism: `std::vector<BuildTuple>::resize(n)` writes `n * 32` bytes of zeros (23 MB) before the copy phase writes
every tuple again. Fresh storage from `operator new` is first touched by the copy itself.

Change: `tuples_` becomes `UninitializedArray<BuildTuple>` (new `src/uninitialized_array.h`).

Source: Birler et al., DaMoN 2024, Section 3.5: the first access to a fresh page should be a write. C++20 implicit
object creation (P0593R6) makes it legal to write `BuildTuple` objects into `operator new` storage.

Result: kept. Both build KPIs are about 7 % faster, the probe KPIs stay the same (`ab.csv`).

The first run of this experiment reported a build 38 % slower. The cause was the benchmark, not the change: the
median of five builds mixed builds into fresh pages with builds into reused memory. The harness now measures the two
cases separately, and the reference was measured again.
