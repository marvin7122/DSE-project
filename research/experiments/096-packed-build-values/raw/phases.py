# E096: medians of the phases over 5 processes, each the median of its 5 executions, ms. Usage: phases.py <results/e096/phases>
import statistics as s, sys, collections
d = sys.argv[1]
table = collections.defaultdict(dict)
for v in ('blocks-timers', 'packed-timers'):
    processes = collections.defaultdict(list)
    for p in range(1, 6):
        rows, parts, at, current = collections.defaultdict(list), [], None, None
        for line in open(f'{d}/{v}-{p}.out'):
            if line.startswith('@'):
                at = line[1:].strip().split(',')
            elif line.startswith('E095P'):
                parts.append([int(x) for x in line.split()[1:]])
            elif line.startswith('E095 '):
                f = line.split()
                tag, t = f[1], int(f[2])
                if tag == 'finalize':
                    current = {'parts': parts, 'at': at, 'finalize': t}
                    parts = []
                elif current is not None:
                    current[tag] = t
                if tag == 'destroy' and current is not None:
                    c, current = current, None
                    if c['at'][2] == '0' or not c['parts']:
                        continue
                    first = min(x[0] for x in c['parts'])
                    rows['collect (first Sink to Finalize)'].append((c['finalize'] - first) / 1e6)
                    rows['CPU time in Sink, all threads'].append(sum(x[3] for x in c['parts']) / 1e6)
                    rows['build (Finalize)'].append((c['released'] - c['finalize']) / 1e6)
                    rows['build: table'].append((c['table'] - c['nulls']) / 1e6)
                    rows['probe (end of Finalize to destroy)'].append((c['destroy'] - c['released']) / 1e6)
        assert len(rows['build (Finalize)']) == 5, (v, p)
        for k, x in rows.items():
            processes[k].append(s.median(x))
    for k, x in processes.items():
        table[k][v] = x
print(f'{"phase":36}{"blocks":>22}{"packed":>22}')
for k, x in table.items():
    print(f'{k:36}' + ''.join(f'{s.median(x[v]):8.1f} ({min(x[v]):.1f}-{max(x[v]):.1f})' for v in ('blocks-timers', 'packed-timers')))
