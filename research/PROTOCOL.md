# Optimization research protocol

Started 2026-12-13 on branch `autoresearch`; restarted on `main` on 2026-12-14 with the paper's table size.

Goal: make the unchained hash table (Birler et al., DaMoN 2024) faster with established data structure engineering
techniques, one documented and measured step at a time, without breaking correctness.

## Loop (one experiment = one pass)

1. Hypothesis. Write `experiments/NNN-<slug>/README.md` before touching code: what changes, which KPI should move
   and by roughly how much, why (mechanism), and the source of the technique (paper, vendor manual, article).
2. Change. One idea per experiment, smallest diff that tests it.
3. Correctness gate. `make` (Debug + ASan/UBSan + all tests), on the build machine (section "Build machine"); the experiment stops if anything fails.
   `kpi_bench` additionally exits 1 on a wrong match count, so a broken candidate cannot report a time.
4. Measure. On the server (`bench-server`, SSH host `bench-server`, reserved slot only), with `research/run_ab.sh`:
   baseline binary A and candidate binary B run alternately, A B A B ..., 9 rounds each (5 up to E017), pinned to
   one core
   (`taskset -c 2`). Alternating cancels slow drift (thermal state, other load); pinning removes migrations.
   `research/bench_server.sh experiment <NNN-slug>` runs steps 3 to 4 from a local checkout (A = HEAD, B = the working
   tree): it refuses to start unless the slot is reserved and the server idle, runs detached from the SSH session, and
   copies the artifacts back into the experiment directory.
5. Decide with the fixed rule of `bench/ab_compare.cpp`. It compares every B run with every A run (81 pairs):
   better = B wins at least 74 pairs and has the lower median, no matter by how little; slower = the mirror, by less
   than 4 %; worse = the mirror, by 4 % or more; else same.
   Keep the change if at least one KPI is better and none is worse. A "slower" KPI does not forbid the change, but the
   README and the log must name it. Otherwise revert and log the negative result.
   History: the rule needed a gain of 2 % up to E013 and of 4 % up to E022. E025 removed the minimum gain, because the
   project accepts every real improvement. Identical programs get a false "better" in about 1 of 100 experiments.
6. Document. Append the outcome to `LOG.md` (newest at the bottom), store raw runs, `ab.csv`, and the
   environment snapshot in the experiment directory, and commit (kept experiments only) with the experiment ID
   in the message.
7. Cite in code. Every kept optimization carries a comment at the code it changes:
   what it does and why, `Source:` the technique's origin, and `Evidence:` the artifact path
   `research/experiments/NNN-<slug>/ab.csv` with the measured change.

## Order of work (`backlog.json`)

The backlog holds the goal, the rules for choosing the next item, and the state of every item. An item counts as done
only with a `LOG.md` entry and an artifact directory. New ideas are appended, so that an idea never interrupts the
current item.

## KPIs (`bench/kpi_bench.cpp`)

The probes and the first two builds use one thread, pinned to core 2; the parallel builds pin worker `w` to CPU `w`.

Paper setup: 720'720 tuples of 32 bytes (Section 4; the "1" behind "720720" is a footnote mark), 4'194'304 probes.

| KPI                 | Path it measures                                   |
|---------------------|----------------------------------------------------|
| build_fresh_ns_per_tuple  | single-threaded build (count, prefix sum, scatter) into fresh pages |
| build_reused_ns_per_tuple | the same build into memory that the process already holds |
| build_parallel8_ns_per_tuple  | collection into 256 partitions plus construction, 8 threads |
| build_parallel16_ns_per_tuple | the same with 16 threads |
| build_parallel1_large_ns_per_tuple | 1 worker, 7'207'200 tuples in 1'024 partitions, more than the L3 cache holds (since E028) |
| build_parallel2_large_ns_per_tuple | the same with 2 workers (since E028) |
| build_parallel8_large_ns_per_tuple | 8 threads, 7'207'200 tuples in 1'024 partitions, more than the L3 cache holds (since E020) |
| probe_miss_ns       | filter rejects (selectivity 0, the hot path)       |
| probe_half_ns       | 50 % hits, unpredictable filter branch             |
| probe_hit_m1_ns     | one match per probe                                |
| probe_hit_m8_ns     | eight matches per probe (duplicate scan)           |

The figure benchmarks (`probe_multiplicity_bench`, `probe_selectivity_bench`, `filter_false_positive_bench`) are run
for the baseline and again at the end, not per experiment.

## Per-query gate (E117)

A rule "no TPC-H query slower by more than x %" counts only if the measurement can resolve x %. Since E117 it is judged
like this (`research/run_gate.sh` measures, `bench/query_gate.cpp` judges, `bench/gate_statistics.h` holds the rules):

- Every start is one DuckDB process with one cold and several counted executions, timed in microseconds; 16 threads are
  pinned. Its value is the median of the counted executions.
- A round starts the baseline and a candidate next to each other, in rotating order; code layouts of the candidate take
  turns. What is compared is the ratio of the pair, never "new against control".
- Per query and number of threads: the slowdown is the 20 % trimmed mean of the paired log ratios, with a 95 % bootstrap
  interval. The limit is 2 % with 1 thread and 3 % with 16. A verdict needs an interval half width of at most half the
  limit; a query whose time is noisier is judged by the processor cycles of the whole start (all threads) under the same
  rule. Without a verdict the query is not passed. No query is left out.
- Rounds per query (at least 20) and what judges it are planned from A/A data (`query_gate plan`) before a candidate is
  measured. A query without a verdict after its rounds gets more (`query_gate more`), as many as the width of its
  interval asks for, up to 100 with 1 thread and 400 with 16; only the width decides this, never the slowdown.
- A start during which other processes used more than 150 ms of processor time (or 5 % of the start's wall time, if
  more) is discarded, listed in `discarded.csv` and repeated, for every binary alike; a machine that does not become
  quiet stops the run.
- A login during a measurement costs processor time: use one shared connection to the server and poll rarely.

    QUERY_GATE=<path of query_gate> research/run_gate.sh plan.csv queries.tsv out layouts <baseline> <layouts...>
    query_gate judge out/times.csv out/cycles.csv out/plan.csv <baseline name> <layout names...>

The TPC-H plan and the A/A data are in `research/experiments/117-query-gate/raw/`. With them a whole gate takes about
80 minutes. On A/A data 0.2 % of 1000 drawn evaluations objected anywhere; these are the rounds that led to the rule for
more rounds, not a fresh run. A probe slowed on purpose was caught in every query that it slowed by 4 % or more, under the
first form of the rule, without more rounds; smaller losses are not proven to be caught.

`query_gate plan` takes a limits file (`threads,query,limit,judged by`) for queries with a limit of their own; one that
is judged by `time-only` never takes its cycles, which hold the start of the process too (E120).

`query_gate judge` counts the pairs of all candidates it is given as rounds. Give it several candidates only for data of
the mode `layouts`, where each round has one pair; data of the mode `each` is judged with one candidate per call.

## Rules

- Correctness before speed: no measurement of a candidate that fails the gate.
- Before the rules of an experiment are committed, show in the plan of the target query that the change takes effect
  there (E118).
- One change per experiment; no retuning of the decision rule after seeing results.
- Negative results are logged like positive ones.
- A change of a shape without a reason in the changed code is compared against a build with an unrelated change (E092).
- Server time only inside a reserved slot (reservation sheet, see the login banner).

## Build machine

Builds, tests, lint runs and benchmarks of this project run on a server, not on the developer's laptop. A clone that
names the server is set up once (local git config, shared by all worktrees; nothing of it is committed):

    git config dse.buildHost <ssh destination>
    git config dse.buildSshOptions '<more ssh options>'            # optional
    git config dse.buildDirectory <directory on the server>        # optional, default autoresearch/dse-build
    git config dse.buildDuckdbDirectory <DuckDB checkout there>    # to lint the extension

Then `make <target>` and the hooks copy the tree to the server and run there (`tools/run_on_build_host.sh`; the commit
gate checks the index, the push gate the pushed commit), and CMake refuses to configure this clone. A server without
clang-tidy gets it from the PyPI wheel `clang-tidy` in the virtual environment `<directory>/tools-venv`. Without the
key (CI, other people) everything runs where it is called.

Every script that measures holds the build lock for its whole run, so that no gate compiles meanwhile. Put this line
at its start (with the configured directory, if it is not the default):

    exec 9>> "$HOME/autoresearch/dse-build/build.lock"; flock 9

## Publishing

`main` changes on the remote only through pull requests, one per experiment or topic; `tools/githooks/pre-push` refuses
a direct push. A pull request is merged with a merge commit, never squashed or rebased, so that the commit hashes named
in the research files stay valid. CodSpeed's report on the pull request is read before the merge. It has limits: it
simulates one thread, models neither the hardware prefetchers nor huge pages, and does not run the DuckDB extension,
only the classes of `src/` that the extension uses (`bench/micro/`). It does not replace the measurements on the server.

## Evidence rule (enforced by `tools/githooks/commit-msg`)

Every performance commit (subject starts with `perf`) carries a trailer
`Perf-Evidence: research/experiments/<NNN-slug>` and stages that artifact directory. The hook rejects the commit
unless the artifact proves the improvement by itself, without trusting any summary:

1. Binding. `fingerprints.txt` holds SHA-256 fingerprints over the git blob ids of every file under `src/`,
   `bench/`, `tests/` and the build files, computed by `research/fingerprint.sh` on the server from the trees that
   were actually built. The candidate fingerprint must equal the staged code; the reference fingerprint must equal
   the parent commit. A measurement of different code, or against a different baseline, cannot be attached.
2. Improvement from raw data. The hook re-runs `ab_compare` on the raw runs `kpis_a.csv` / `kpis_b.csv`; the result
   must equal the committed `ab.csv` and show at least one KPI "better" and none "worse" (decision rule above).
3. Untouched harness. A perf commit may not change the measurement code (`kpi_bench`, `ab_compare`, workload
   generator, probe measurement, options, research scripts, hooks) and may not delete or change test lines.
   Harness changes go into separate `harness:` commits, which re-measure nothing and are reviewed on their own.

Limits, stated honestly: the hook proves that the committed raw runs belong to this code and support the verdict.
It cannot prove that the raw runs were produced by the server rather than typed in. That last step is closed by
reproduction: `research/run_experiment.sh` on the same server with the same commits must reproduce the verdict,
and a spot check by a human (re-running one experiment at random) is the strongest available evidence.

## Citing in code

Every kept optimization carries, at the code it changes:

    // Optimization E<NNN>: <what it does and why>.
    // Source: <paper section, manual, or article>.
    // Evidence: research/experiments/<NNN-slug>/ab.csv.

The comment names the file but no numbers: a number added after the measurement would change the measured code.
