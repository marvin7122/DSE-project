# E128: one line per query, `name<tab>database<tab>SQL`, as research/run_gate.sh reads them. Comments are removed and
# line breaks become blanks; texts between quotes stay as they are.
import json, re, sys

token = re.compile(r"""('(?:[^']|'')*'|"(?:[^"]|"")*")|(--[^\n]*|/\*.*?\*/)|(\s+)""", re.S)
for row in json.load(open(sys.argv[1])):
    text = token.sub(lambda m: m.group(1) or ' ', row['query']).strip().rstrip(';').strip()
    assert '\t' not in text and '\n' not in text, row['query_nr']
    print(f"tpcds{row['query_nr']}\t{sys.argv[2]}\t{text};")
