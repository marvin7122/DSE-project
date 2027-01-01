# E128: explain every difference of the sorted results of ours and DuckDB. Usage: differences.py <folder of correct.sh>
# A line pair may differ only in floating-point fields, by at most 1e-9 of the value.
import pathlib, sys

folder = pathlib.Path(sys.argv[1]) / 'out'
empty = []
for ours in sorted(folder.glob('*-ours.csv')):
    other = ours.with_name(ours.name.replace('-ours', '-duckdb'))
    a, b = ours.read_text().splitlines(), other.read_text().splitlines()
    name = ours.name[:-len('-ours.csv')]
    if not a:
        empty.append(name)
    if a == b:
        continue
    assert len(a) == len(b), f'{name}: {len(a)} lines against {len(b)}'
    lines, largest = 0, 0.0
    for x, y in zip(a, b):
        if x == y:
            continue
        lines += 1
        left, right = x.split(','), y.split(',')
        assert len(left) == len(right), f'{name}: {x} | {y}'
        for u, v in zip(left, right):
            if u != v:
                assert '.' in u and '.' in v, f'{name}: not floating-point: {x} | {y}'
                largest = max(largest, abs(float(u) - float(v)) / max(abs(float(u)), abs(float(v))))
    assert largest <= 1e-9, f'{name}: relative difference {largest}'
    print(f'{name}: {lines} of {len(a)} lines differ, floating-point fields only, relative difference at most {largest:.1e}')
print(f'empty results (name-threads): {len(empty)} {" ".join(empty)}')
