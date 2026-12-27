# E095 part A: tables from the raw files. Usage: analyze_a.py <results/e095/a>
import csv, glob, gzip, re, statistics as s, sys, collections
d = sys.argv[1]
def med(x): return s.median(x) if x else float('nan')
def show(label, values, fmt='.1f'):
    print(f'  {label:34}' + ''.join(f'{med(values[v]):10{fmt}} ({min(values[v]):{fmt}}-{max(values[v]):{fmt}})' if values[v] else '         -' for v in ('sink', 'blocks')))
def executions(path):
    """Yield (setting, repetition, seconds, [E095 lines]) per statement."""
    label, lines = None, []
    for line in open(path):
        if line.startswith('@'): label, lines = line[1:].strip().split(','), []
        elif line.startswith('E095'): lines.append(line.split())
        elif 'Run Time' in line:
            yield label[1], int(label[2]), float(line.split('real')[1].split()[0]), lines
            label_done, lines = label, []
for kind in ('plain', 'timers'):
    print(f'== {kind}: ms per execution, median over processes of the per-process median (min-max)')
    real = {'sink': [], 'blocks': []}
    for v in real:
        for p in range(1, 11):
            real[v].append(med([1000 * t for st, rep, t, _ in executions(f'{d}/{kind}/{v}-{p}.out') if st == 'true' and rep]))
    show('real', real)
print('== timers: phases, ms (cpu = CPU seconds of all threads in Sink, ms)')
ph = collections.defaultdict(lambda: {'sink': [], 'blocks': []})
for v in ('sink', 'blocks'):
    for p in range(1, 11):
        rows = collections.defaultdict(list)
        lines = []
        for l in open(f'{d}/timers/{v}-{p}.out'):
            if l.startswith('@'): at = l[1:].strip().split(','); 
            elif l.startswith('E095'): lines.append((at, l.split()))
        current = None; parts = []
        for at, f in lines:
            if f[0] == 'E095P':
                parts.append([int(x) for x in f[1:]]); continue
            tag, t = f[1], int(f[2])
            if tag == 'finalize': current = {'parts': parts, 'at': at, 'finalize': (t, f)}; parts = []
            elif current is not None: current[tag] = (t, f)
            if tag == 'destroy' and current is not None:
                c = current; current = None
                if c['at'][2] == '0' or len(c['parts']) == 0: continue
                big = c['parts']; ms = 1e-6
                first = min(x[0] for x in big); ends = [x[1] for x in big]
                r = lambda k, v_: rows[k].append(v_)
                r('collect (first Sink to Finalize)', (c['finalize'][0] - first) * ms)
                r('last Combine - first Combine', (max(ends) - min(ends)) * ms)
                r('last Combine - median Combine', (max(ends) - med(ends)) * ms)
                r('start spread of threads', (max(x[0] for x in big) - first) * ms)
                r('threads with rows', len(big))
                r('wall in Sink, mean per thread', sum(x[2] for x in big) / len(big) * ms)
                r('wall in Sink, max thread', max(x[2] for x in big) * ms)
                r('cpu in Sink, all threads', sum(x[3] for x in big) * ms)
                r('max rows / mean rows', max(x[4] for x in big) / (sum(x[4] for x in big) / len(big)))
                prev = c['finalize'][0]
                for k in ('filters', 'nulls', 'table', 'released'):
                    r('build: ' + k, (c[k][0] - prev) * ms); prev = c[k][0]
                r('build total', (c['released'][0] - c['finalize'][0]) * ms)
                r('probe (end of Finalize to destroy)', (c['destroy'][0] - c['released'][0]) * ms)
                r('faults in build', int(c['released'][1][5]) - int(c['finalize'][1][5]))
                r('faults in probe', int(c['destroy'][1][5]) - int(c['released'][1][5]))
                r('ctx switches in build', int(c['released'][1][6]) + int(c['released'][1][7]) - int(c['finalize'][1][6]) - int(c['finalize'][1][7]))
        for k, x in rows.items(): ph[k][v].append(med(x))
for k, x in ph.items(): show(k, x, '.2f')
print('== plain: per process (8 executions of the join, 4 of them unchained... see script), median (min-max)')
keys = collections.defaultdict(lambda: {'sink': [], 'blocks': []})
for v in ('sink', 'blocks'):
    for p in range(1, 11):
        for l in open(f'{d}/plain/{v}-{p}.system'):
            k, x = l.split(); keys[k][v].append(int(x))
        t = open(f'{d}/plain/{v}-{p}.time').read().split()
        for k in ('faults', 'ctx_voluntary', 'ctx_involuntary', 'user', 'sys'):
            keys['process ' + k][v].append(float(t[t.index(k) + 1]))
for k, x in keys.items():
    if any(x['sink']) or any(x['blocks']): show(k, x, '.2f' if k in ('process user', 'process sys') else '.0f')
print('== perf: per execution (rep 1-5, unchained), by phase; cycles in 1e9, DRAM fills in 1e6, faults and switches as counts')
pm = collections.defaultdict(lambda: {'sink': [], 'blocks': []})
for v in ('sink', 'blocks'):
    for p in range(1, 11):
        windows, parts, cur = [], [], None
        at = None
        for l in open(f'{d}/perf/{v}-{p}.out'):
            if l.startswith('@'): at = l[1:].strip().split(',')
            elif l.startswith('E095P'): parts.append(int(l.split()[1]))
            elif l.startswith('E095 '):
                f = l.split(); tag, t = f[1], int(f[2])
                if tag == 'finalize': cur = {'collect': (min(parts), t), 'keep': at[2] != '0', 'f': t}; parts = []
                elif tag == 'released': cur['build'] = (cur['f'], t); cur['r'] = t
                elif tag == 'destroy' and cur:
                    cur['probe'] = (cur['r'], t)
                    if cur['keep']: windows.append(cur)
                    cur = None
        assert len(windows) == 5, (v, p, len(windows))
        spans = sorted((w[ph_][0], w[ph_][1], ph_) for w in windows for ph_ in ('collect', 'build', 'probe'))
        import bisect
        starts = [x[0] for x in spans]; total = collections.Counter()
        for l in gzip.open(f'{d}/perf/{v}-{p}.samples.gz', 'rt'):
            f = l.split()
            t = int(float(f[0].rstrip(':')) * 1e9); period, event = int(f[1]), f[2].rstrip(':')
            i = bisect.bisect_right(starts, t) - 1
            if i >= 0 and t <= spans[i][1]: total[spans[i][2], event] += period
        for (phase, event), x in total.items():
            scale = 1e9 if event.startswith('cycles') else 1e6 if 'fills' in event else 1
            pm[phase, event][v].append(x / 5 / scale)
for k in sorted(pm): show(' '.join(k), pm[k], '.3f')
print('== umc: DRAM traffic per phase, GiB and GiB/s (5 ms intervals, system wide)')
um = collections.defaultdict(lambda: {'sink': [], 'blocks': []})
for v in ('sink', 'blocks'):
    for p in range(1, 6):
        t0 = int(open(f'{d}/umc/{v}-{p}.start').read())
        samples = collections.defaultdict(lambda: [0, 0])
        for l in open(f'{d}/umc/{v}-{p}.csv'):
            f = l.split(',')
            if len(f) > 3 and '.rd' in f[3]: samples[float(f[0])][0] += float(f[1])
            elif len(f) > 3 and '.wr' in f[3]: samples[float(f[0])][1] += float(f[1])
        times = sorted(samples)
        windows, parts, cur, at = [], [], None, None
        for l in open(f'{d}/umc/{v}-{p}.out'):
            if l.startswith('@'): at = l[1:].strip().split(',')
            elif l.startswith('E095P'): parts.append(int(l.split()[1]))
            elif l.startswith('E095 '):
                f = l.split(); tag, t = f[1], int(f[2])
                if tag == 'finalize': cur = {'collect': (min(parts), t), 'keep': at[2] != '0', 'f': t}; parts = []
                elif tag == 'released': cur['build'] = (cur['f'], t); cur['r'] = t
                elif tag == 'destroy' and cur:
                    cur['probe'] = (cur['r'], t)
                    if cur['keep']: windows.append(cur)
                    cur = None
        # perf starts its clock a few milliseconds after the start stamp, so the windows are shifted by less than that.
        for phase in ('collect', 'build', 'probe'):
            rd = wr = dur = 0.0
            for w in windows:
                a, b = [(x - t0) / 1e9 for x in w[phase]]; prev = 0.0
                for t in times:
                    overlap = max(0.0, min(b, t) - max(a, prev))
                    if overlap > 0:
                        share = overlap / (t - prev); rd += samples[t][0] * share * 64; wr += samples[t][1] * share * 64
                    prev = t
                dur += b - a
            um[phase + ' read GiB'][v].append(rd / len(windows) / 2**30)
            um[phase + ' write GiB'][v].append(wr / len(windows) / 2**30)
            um[phase + ' GiB/s'][v].append((rd + wr) / dur / 2**30)
for k, x in um.items(): show(k, x, '.2f')
