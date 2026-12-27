# E098: shares of the sampled events by class and by function. Usage: analyze_profile.py <results/e098/report>
import collections, re, sys
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from classify import CLASSES, class_of

d = sys.argv[1]
EVENTS = {'cycles': 'cycles', 'ls_any_fills_from_sys.dram_io_all': 'dram', 'ls_l1_d_tlb_miss.all_l2_miss': 'dtlb'}
SHAPES = ('sparse_one_column sparse_one_null sparse_three_columns sparse_text sparse_ten_percent_match sparse_duplicates '
          'dense_duplicates dense_skewed dense_three_columns dense_orders_three_columns').split()
SHAPE_CLASSES = [  # the first match wins; our functions by the phase that calls them
    ('kernel', r'^\[k\]'),
    ('build', r'dse::.*(::Finalize|build_partition|try_build|collect_ranges_in_parallel|finish_collecting|count_tuples|build_table|'
              r'mark_present_keys|place_unique_values|place_grouped_values|fill_in_parallel|number_rows|push_scan_filters|'
              r'build_slot_range|BasicDenseKeyTable<[^(]*>::BasicDenseKeyTable|BuildSideState|BuildPartState)'),
    ('probe', r'dse::.*(find_unique_matches|for_each_match|probe_chunk|ExecuteInternal|visit_matches|find_matches|GetDataInternal|'
              r'gather_rows|dse::write_values)'),
    ('collect', r'dse::.*(::Sink|PackedKeys|write_tuple_values|KeyRange|BasicTupleCollector|mark_nulls|::Combine|PackedValues)'),
    ('ours, other', r'dse::'),
    ('scan and filters', None),
    ('above the join', r'Aggregat|SumState|ScalarFunction|ExpressionExecutor|LengthFun|StringLengthOperator|UnaryExecutor|'
                       r'BinaryExecutor|ScalarExecutor|CountFunction'),
    ('other', r''),
]
SCAN = ('Scan and decompression', 'Filters that joins send to the scans')


def shape_class(line):
    for name, pattern in SHAPE_CLASSES:
        if pattern is None:
            if class_of(line) in SCAN or re.search(r'ComparisonFilterExecutor|Checksum', line):
                return name
        elif re.search(pattern, line):
            return name


def read(path):
    """{event: {symbol line: period}} of one report."""
    events, current = collections.defaultdict(collections.Counter), None
    for line in open(path, errors='replace'):
        header = re.match(r"# Samples: .* of event '([^']*)'", line)
        if header:
            current = EVENTS[header.group(1).split(':')[0]]
            continue
        fields = line.split(None, 1)
        if len(fields) == 2 and fields[0].isdigit():
            events[current][fields[1].rstrip()] += int(fields[0])
    assert set(events) == set(EVENTS.values()), (path, list(events))
    return events


def short(line):
    line = line.replace('duckdb::', '').replace('(anonymous namespace)::', '').replace('unsigned long', 'u64')
    line = re.sub(r', std::allocator<[^<>]*(<[^<>]*>)?[^<>]*>', '', line)
    return line[:150]


def total_of(events):
    return {e: sum(c.values()) for e, c in events.items()}


for threads in (16, 1):
    merged = collections.defaultdict(collections.Counter)
    per_query = {}
    for n in range(1, 23):
        events = read(f'{d}/tpch{n}-{threads}.txt')
        per_query[n] = events
        for e, c in events.items():
            merged[e].update(c)
    total = total_of(merged)
    print(f'## TPC-H classes, {threads} threads: class, % of cycles, % of DRAM fills, % of data TLB misses')
    for name in dict.fromkeys([name for name, _ in CLASSES] + ['Other']):
        print(f'{name},' + ','.join(f'{100 * sum(v for k, v in merged[e].items() if class_of(k) == name) / total[e]:.1f}'
                                   for e in ('cycles', 'dram', 'dtlb')))
    print(f'## TPC-H per query, {threads} threads: query, % of all cycles, % of the query in our functions, in the kernel')
    for n, events in per_query.items():
        cycles = sum(events['cycles'].values())
        ours = sum(v for k, v in events['cycles'].items() if class_of(k) == 'Our joins and aggregation')
        kernel = sum(v for k, v in events['cycles'].items() if class_of(k) == 'Kernel')
        print(f'q{n},{100 * cycles / total["cycles"]:.1f},{100 * ours / cycles:.1f},{100 * kernel / cycles:.1f}')
    print(f'## TPC-H functions, {threads} threads: % cycles, % DRAM fills, % TLB misses, function, queries with most of it')
    functions = sorted((k for k in merged['cycles'] if not k.startswith('[k]')), key=lambda k: -merged['cycles'][k])
    ours = [k for k in functions if 'dse::' in k and merged['cycles'][k] >= 0.0025 * total['cycles']]
    others = [k for k in functions if 'dse::' not in k][:30]
    for k in ours + others:
        where = sorted(per_query, key=lambda n: -per_query[n]['cycles'][k])[:3]
        print(','.join(f'{100 * merged[e][k] / total[e]:.2f}' for e in ('cycles', 'dram', 'dtlb')) + f',"{short(k)}",' +
              ' '.join(f'q{n}:{100 * per_query[n]["cycles"][k] / sum(per_query[n]["cycles"].values()):.0f}%' for n in where))
    print(f'## TPC-H, {threads} threads: our cycles by phase, % of all cycles')
    phases = collections.Counter()
    for k, v in merged['cycles'].items():
        if 'dse::' in k:
            phases['dense aggregation' if 'DenseAggregate' in k or 'find_runs' in k or 'DenseGroup' in k else shape_class(k)] += v
    for k, v in phases.most_common():
        print(f'{k},{100 * v / total["cycles"]:.2f}')

names = [n for n, _ in SHAPE_CLASSES]
for threads in (16, 1):
    print(f'## shapes, {threads} threads: shape, ' + ', '.join(f'% cycles {n}' for n in names) + ', then % of DRAM fills by the same classes')
    functions = []
    for shape in SHAPES:
        events = read(f'{d}/{shape}-{threads}.txt')
        total = total_of(events)
        row = [shape]
        for e in ('cycles', 'dram'):
            row += [f'{100 * sum(v for k, v in events[e].items() if shape_class(k) == n) / total[e]:.0f}' for n in names]
        print(','.join(row))
        for k, v in events['cycles'].most_common():
            if v >= 0.02 * total['cycles'] and not k.startswith('[k]'):
                functions.append(f'{shape},' + ','.join(f'{100 * events[e][k] / total[e]:.1f}' for e in ('cycles', 'dram', 'dtlb')) + f',"{short(k)}"')
    print(f'## shapes, {threads} threads: functions with at least 2 % of the cycles: shape, % cycles, % DRAM fills, % TLB misses, function')
    print('\n'.join(f for f in functions if 'dse::' in f or threads == 16))
