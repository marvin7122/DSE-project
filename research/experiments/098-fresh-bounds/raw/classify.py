# E098: classes of functions, by name, as used for the bounds in TECHNIQUES.md.
# Usage: classify.py <directory with tpch<N>.txt>  (lines: "<period> [.|k] <symbol>")
import collections, glob, re, sys

CLASSES = [  # the first match wins; fitted so that the raw data of E081 and E078 give the table of TECHNIQUES.md
    ('Kernel', r'^\[k\]'),
    ('Our joins and aggregation', r'dse::'),
    ('Filters that joins send to the scans', r'PrefixRangeFilter|BloomFilter|BFTableFilter|PerfectHashJoinFilter|DynamicFilter'),
    ('Other', r'ComparisonFilterExecutor|Checksum|duckdb::ClusteredAggr::|duckdb::Hash<|VectorOperations::(Combine)?Hash|TemplatedLoop(Combine)?Hash|TightLoop'),
    ("DuckDB's joins", r'JoinHashTable|PhysicalHashJoin|PerfectHashJoinExecutor|PhysicalComparisonJoin|PhysicalRangeJoin|PhysicalNestedLoopJoin|PhysicalBlockwiseNLJoin|PhysicalDelimJoin|TemplatedMatch|RowMatcher'),
    ("DuckDB's row format and hashing", r'TupleData|RadixPartitioning|HashBytes'),
    ("DuckDB's aggregation", r'AggregateHashTable|Aggregate|SumState|ClusteredAggr|CountFunction|MinMax'),
    ('Scan and decompression', r'fastunpack|Bitpacking|fsst|FSST|DeltaDecode|CompressedString|DictionaryCompression|ColumnData|ColumnScan|RowGroup|CollectionScan|ColumnSegment|RLEScan|RoaringScan|ALPScan|Uncompressed|ZSTD|LZ4|BlockManager|BufferManager|duckdb::.*Scan(State|Partial|Vector)'),
]

def class_of(line):
    for name, pattern in CLASSES:
        if re.search(pattern, line):
            return name
    return 'Other'

def read(path):
    for line in open(path):
        fields = line.strip().split(None, 1)
        if len(fields) == 2 and fields[0].isdigit():
            yield int(fields[0]), fields[1]

if __name__ == '__main__':
    total, per_class = 0, collections.Counter()
    for path in glob.glob(sys.argv[1] + '/tpch*.txt'):
        for period, line in read(path):
            per_class[class_of(line)] += period
            total += period
    for name in dict.fromkeys([name for name, _ in CLASSES] + ['Other']):
        print(f'{name:40}{100 * per_class[name] / total:6.1f} %')
