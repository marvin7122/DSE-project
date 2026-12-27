# DSE WS26: Unchained Hash Table

Project for the Practical Course "Data Structure Engineering" (TUM, WS 2026/27),
Chair for Decentralized Information Systems and Data Management.
Advisors: M.Sc. Marcus Müller, M.Sc. Duy Nguyen.

Topic: implement and evaluate the unchained hash table from Birler et al.,
"Simple, Efficient, and Robust Hash Tables for Join Processing" (DaMoN 2024),
[doi:10.1145/3662010.3663442](https://doi.org/10.1145/3662010.3663442).

[![CodSpeed](https://img.shields.io/endpoint?url=https://codspeed.io/badge.json)](https://codspeed.io/marvin7122/DSE-project)


## Build machine

With `git config dse.buildHost <ssh destination>`, everything that compiles, tests, lints or measures runs on that
machine, and local CMake configure runs are refused. See `research/PROTOCOL.md`, section "Build machine".

## Layout

| Path            | Content                                                   |
|-----------------|-----------------------------------------------------------|
| `journal.md`    | Developer journal, newest entry on top                    |
| `report/`       | LaTeX research report (`make` -> `report/build/main.pdf`) |
| `research/experiments/` | Performance changes with their raw measurements     |
| `bench/micro/`  | Google Benchmark suite that CodSpeed tracks in CI (`make micro`) |
