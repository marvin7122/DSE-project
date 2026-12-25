# E069: less work around the probe in the DuckDB extension

Status: kept (2026-12-25). The expectation was written before the implementation.

## Question

With the table of E067, the joins with customer and part at scale factor 1 and one thread still take 38 and 62 % longer than with
DuckDB's array. The table is then small enough for the caches, so the time around the probe should dominate.

## Change

- The probe reads the keys directly from the column instead of a list of key and row number.
- For unique build keys, the matches are written to lists of sufficient size without a test per match.
- The output refers to the list of matching rows instead of a copy.
- If every probe row has exactly one match, the output refers to the probe columns directly, as DuckDB's array join does.

## Hypothesis

Scale factor 1, one thread: customer-orders and part-lineitem take at least 25 % less time than in E067 and at most 10 % longer than with
DuckDB's array. The large joins of scale factor 10 gain less than 10 %.

## Result (`raw/`, medians in ms; "before" is the version of E067)

| Query | Data | Threads | DuckDB's join | Before | Now | Now against DuckDB |
|---|---|---|---|---|---|---|
| customer-orders | SF 1 | 1 | 7 | 11 | 9 | +29 % |
| part-lineitem | SF 1 | 1 | 25 | 40 | 28 | +12 % |
| orders-lineitem | SF 1 | 1 | 121 | 52 | 40 | -67 % |
| filtered orders-lineitem | SF 1 | 1 | 61 | 35 | 30 | -51 % |
| customer-orders | SF 10 | 1 | 515 | 112 | 84 | -84 % |
| part-lineitem | SF 10 | 1 | 2127 | 416 | 304 | -86 % |
| orders-lineitem | SF 10 | 1 | 1795 | 425 | 330 | -82 % |
| filtered orders-lineitem | SF 10 | 1 | 1098 | 402 | 340 | -69 % |
| customer-orders | SF 10 | 16 | 49 | 15 | 13 | -73 % |
| part-lineitem | SF 10 | 16 | 164 | 37 | 30 | -82 % |
| orders-lineitem | SF 10 | 16 | 175 | 65 | 57 | -67 % |
| filtered orders-lineitem | SF 10 | 16 | 103 | 50 | 48 | -53 % |
| 22 TPC-H queries | SF 10 | 16 | 1196 | 1091 | 1063 | -11.1 % |

- Partly confirmed: at scale factor 1 with one thread, part-lineitem takes 30 % less time than before, customer-orders only 18 %. Both are
  still slower than with DuckDB's array, by 12 and 29 %.
- Refuted, in our favour: the joins at scale factor 10 gain up to 27 %, not less than 10 %.
