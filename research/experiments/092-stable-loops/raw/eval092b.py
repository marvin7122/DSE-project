# The check of E089 and the second TPC-H run of E092. Usage: eval092b.py <dir with e089-*.csv and tpch-second/>
import csv,glob,statistics as s,sys
d=sys.argv[1]
per={}
for v in ('cores-stable','stable'):
    for f in sorted(glob.glob(f'{d}/e089-1threads-{v}-round*.csv')):
        t={}
        for x in csv.DictReader(open(f)):
            if x['repetition']!='0' and x['unchained']=='true': t.setdefault(x['query'],[]).append(1000*float(x['seconds']))
        for q,y in t.items(): per.setdefault((q,v),[]).append(s.median(y))
print('E089 check, 1 thread: cores-stable, stable, change of the median')
for q in dict.fromkeys(k[0] for k in per):
    a,b=per[q,'cores-stable'],per[q,'stable']
    print(f"  {q:27} {'/'.join(f'{x:.0f}' for x in a)}  {'/'.join(f'{x:.0f}' for x in b)}  {s.median(a):.0f} {s.median(b):.0f} {100*(s.median(b)/s.median(a)-1):+.1f}%")
vs=('control','sink','stable','aligned'); sums={}
for r in range(1,17):
    for v in vs:
        t={}
        for x in csv.DictReader(open(f'{d}/tpch-second/both-16threads-{v}-round{r}.csv')):
            if x['repetition']!='0' and x['unchained']=='true': t.setdefault(x['query'],[]).append(float(x['seconds']))
        sums[v,r]=sum(s.median(y) for y in t.values())
for v in ('control','stable','aligned'):
    q=[sums[v,r]/sums['sink',r] for r in range(1,17)]
    print(f'TPC-H second run {v}/sink: 16 rounds, median {s.median(q):.4f} min {min(q):.4f} max {max(q):.4f}')
for v in vs: print(f'TPC-H second run {v}: median of sums {s.median(sums[v,r] for r in range(1,17)):.3f} s')
