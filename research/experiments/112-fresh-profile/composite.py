"""E112: queries with a composite-key join, as they are and with a redundant one-column semi join that pushes a bitmap
of one key column into the scan of lineitem (stands in for a filter the composite join itself would push)."""
import json, os, pathlib, re, statistics, subprocess, sys

home = pathlib.Path.home() / 'autoresearch'
database = str(home / 'queue-2026-12-23/traces-sf10/tpch.duckdb')
binary = str(home / 'duckdb/bin/packed6')
results = home / 'duckdb/e112/composite'

PREDICATES = {
    9: ("AND p_name LIKE '%green%'",
        " AND l_partkey IN (SELECT p_partkey FROM part WHERE p_name LIKE '%green%')"),
    20: ("AND l_suppkey = ps_suppkey",
         " AND l_partkey IN (SELECT p_partkey FROM part WHERE p_name LIKE 'forest%')"),
    5: ("AND r_name = 'ASIA'",
        " AND l_suppkey IN (SELECT s_suppkey FROM supplier, nation, region WHERE s_nationkey = n_nationkey"
        " AND n_regionkey = r_regionkey AND r_name = 'ASIA')"),
}

def shell(script):
    done = subprocess.run([binary, '-readonly', '-noheader', '-list', database], input=script, capture_output=True,
                          text=True, check=True)
    assert 'rror' not in done.stderr, done.stderr
    return done.stdout, done.stderr

def queries(number):
    text = shell(f'SELECT query FROM tpch_queries() WHERE query_nr = {number};')[0].strip().rstrip(';')
    anchor, addition = PREDICATES[number]
    anchors = list(re.finditer(r'\s+'.join(map(re.escape, anchor.split())), text))
    assert len(anchors) == 1, (number, len(anchors))
    end = anchors[0].end()
    return {'original': text, 'filtered': text[:end] + addition + text[end:]}

def settings(value, threads):
    return f'SET threads = {threads};\nSET unchained_join = {value};\nSET unchained_aggregate = {value};\n'

if sys.argv[1] == 'check':
    results.mkdir()
    for number in PREDICATES:
        outputs = {name: shell(settings('true', 1) + text + ';\n')[0] for name, text in queries(number).items()}
        print(f'q{number}: results equal: {outputs["original"] == outputs["filtered"]}')
        for name, text in queries(number).items():
            plan = shell(settings('true', 1) + f'EXPLAIN (ANALYZE, FORMAT json) {text};\n')[0]
            def show(node):
                info = node.get('extra_info') or {}
                if 'JOIN' in node.get('name', '') or str(info.get('Table', '')).endswith('lineitem'):
                    print(f'  {name} {node["name"].strip()} rows={node["intermediate_rows"]} {info.get("Conditions", "")}')
                for child in node.get('children', []):
                    show(child)
            for child in json.loads(plan[plan.index('{'):])['operator']:
                show(child)
elif sys.argv[1] == 'run':
    round_number, threads = int(sys.argv[2]), int(sys.argv[3])
    cases = [(n, name, value) for n in PREDICATES for name in ('original', 'filtered') for value in ('true', 'false')]
    if round_number % 2 == 0:
        cases.reverse()
    for number, name, value in cases:
        script = settings(value, threads)
        for repetition in range(6):
            script += f'.output /dev/null\n.timer on\n{queries(number)[name]};\n.timer off\n.output\n'
        out, err = shell(script)
        seconds = [float(x) for x in re.findall(r'real\s+([0-9.]+)', out + err)]
        assert len(seconds) == 6, (number, len(seconds))
        with open(results / f'{threads}threads.csv', 'a') as file:
            for repetition, second in enumerate(seconds):
                file.write(f'q{number},{name},{value},{round_number},{repetition},{second}\n')
else:
    for threads in (1, 16):
        rounds = {}
        for line in (results / f'{threads}threads.csv').read_text().split():
            query, name, value, round_number, repetition, second = line.split(',')
            if repetition != '0':
                rounds.setdefault((query, name, value), {}).setdefault(round_number, []).append(float(second) * 1000)
        for key, by_round in rounds.items():
            medians = [statistics.median(v) for v in by_round.values()]
            print(f'{threads:2} threads {key[0]:4} {key[1]:9} unchained={key[2]:5} {statistics.median(medians):8.1f} ms'
                  f' (rounds {min(medians):.1f}-{max(medians):.1f})')
