# Project plan (draft, 2026-12-13)

Final deadline: 2027-02-25 (code, report, slides). Total: 300 h.

## Weeks

| Week | Dates         | Hours | Goal                        | Done when |
|------|---------------|-------|-----------------------------|-----------|
| 1    | 14.12 – 20.12 | 30    | Understand and set up       | A join with a chained table runs and is timed |
| 2    | 21.12 – 27.12 | 20    | Unchained: layout, hashing  | Layout explained in your own words; hash function tested |
| 3    | 28.12 – 03.01 | 25    | Unchained: build            | Every inserted tuple is in the right bucket |
| 4    | 04.01 – 10.01 | 35    | Unchained: probe            | Results match std::unordered_map |
| 5    | 11.01 – 17.01 | 35    | Bloom tags, parallel build  | Tests pass with several threads, sanitizers clean |
| 6    | 18.01 – 24.01 | 35    | Competitor and benchmarks   | First comparison plot |
| 7    | 25.01 – 31.01 | 28    | Profile                     | The main costs are named, with perf output |
| 8    | 01.02 – 07.02 | 27    | Optimize                    | Each change has a before/after number; code freeze |
| 9    | 08.02 – 14.02 | 30    | Report                      | Full draft |
| 10   | 15.02 – 19.02 | 15    | Slides, report revision     | Both can be shown to someone |
| -    | 20.02 – 25.02 | 20    | Buffer and submission       | Submitted |

## This week (30 h)

| Day      | Hours | Task |
|----------|-------|------|
| Mon 14.12 | 4.5  | Paper: abstract, introduction, figures. Three sentences in journal.md. Send the advisor questions |
| Tue 15.12 | 4    | Background: hash joins, chaining, open addressing |
| Wed 16.12 | 4    | CMake: one program, one passing test, sanitizers on |
| Thu 17.12 | 6    | Chained table: insert and lookup, with tests |
| Fri 18.12 | 5    | Data generator and join of two relations, checked for correctness |
| Sat 19.12 | 4    | Time the join; try perf stat once |
| Sun 20.12 | 2.5  | Paper: layout and build sections. Write down hours and open questions; adjust week 2 |

## Weekly routine

Each Sunday, 30 minutes: compare hours and "done when" with the table, then
split the next week into days.

## If time runs short, cut in this order

1. Extra optimizations
2. Extra competitors (keep one)
3. Extra background text in the report

Keep: correct code, tests, readable code, one honest comparison.

## Ask the advisors

- Is the 15.10.2026 date for the first slides right?
- Is a written report required, or is a presentation enough?
- Which competitors and which server matter for grading?
