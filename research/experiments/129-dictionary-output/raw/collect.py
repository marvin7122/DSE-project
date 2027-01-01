# E129: every judged ratio as one table. Usage: collect.py <folder of the judge files> <out.csv>
import pathlib, re, sys
folder = pathlib.Path(sys.argv[1])
with open(sys.argv[2], 'w') as out:
    out.write('run,binary,against,threads,query,rounds,slowdown_percent,lower_percent,upper_percent\n')
    for path in sorted(folder.glob('judge-*.txt')):
        m = re.fullmatch(r'judge-(targets|rest|rule|more|confirm)-(vs-duckdb-)?(.+)\.txt', path.name)
        if not m:
            continue
        run, vs, name = m.groups()
        # In the runs "rule" and "more" the file "duckdb" compares DuckDB with packed11.
        binary, against = name, 'duckdb' if vs else 'packed11'
        for line in path.read_text().splitlines():
            f = line.split()
            if len(f) >= 9 and f[0].isdigit():
                values = [x.rstrip('%').lstrip('+') for x in f[4:7]]
                out.write(','.join([run, binary, against, f[0], f[1], f[3], *values]) + '\n')
