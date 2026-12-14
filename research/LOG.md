# Optimization log

One entry per experiment, newest at the bottom. Protocol: `PROTOCOL.md`. Each entry links its artifact directory.

## First loop (2026-12-13, branch `autoresearch`), superseded

Its baseline and E001a (tuple storage without zero-initialization, build 9.8 % faster) used 7'207'200 tuples, ten times
the paper's table size, so the loop was restarted. The raw runs stay on the branch and on the server.

## E000 baseline (2026-12-14)

Directory entries hold tuple positions. A/A noise is below 2 % for every KPI. `experiments/000-baseline/`.

## E002 tuple addresses in the directory (2026-12-14): kept

probe_hit_m1 -10.4 %, probe_hit_m8 -7.6 %, probe_half -4.9 %, others same. `experiments/002-directory-addresses/`.
