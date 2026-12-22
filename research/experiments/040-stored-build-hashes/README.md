# E040: keep the build hashes between the count pass and the copy pass

Status: rejected (2026-12-22). Baseline: E037.

Change: `OptimizedBuildPolicy::kStoreBuildHashes` becomes `true`. The copy pass then reads the hashes that the count pass
computed, instead of computing them again from the keys.

Expectation: no KPI gets better by more than 2 %. Since E037 a hash costs one `crc32` and one multiplication, about as
much as the load that replaces it, and the copy pass reads every tuple anyway. The 8 bytes per tuple also take space in
the L2 cache. If this holds, the hash is not what makes small builds slow.

## Result (server, 9 rounds, `ab.csv`)

No KPI is better. `build_parallel16` is worse (+4.7 %), and the large builds with 1 and 2 workers are slower (+0.9 and
+1.3 %). The expectation holds: the hash is not what makes small builds slow. The change was not merged.
