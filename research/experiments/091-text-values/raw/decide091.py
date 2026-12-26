# TPC-H ratios of E091 and the rounds of the shapes. Usage: decide091.py <dir with both-*.csv and shapes-*.csv>
import csv,glob,statistics as s,sys
d=sys.argv[1]; vs=('control','sink','text'); sums={}; duck={}
rounds=range(1,len(glob.glob(f'{d}/both-16threads-sink-round*.csv'))+1)
for r in rounds:
    for v in vs:
        t={}
        for x in csv.DictReader(open(f'{d}/both-16threads-{v}-round{r}.csv')):
            if x['repetition']!='0': t.setdefault((x['unchained'],x['query']),[]).append(float(x['seconds']))
        sums[v,r]=sum(s.median(y) for k,y in t.items() if k[0]=='true'); duck[v,r]=sum(s.median(y) for k,y in t.items() if k[0]=='false')
for v in ('text','control'):
    q=[sums[v,r]/sums['sink',r] for r in rounds]
    print(f'{v}/sink: {len(q)} rounds, median {s.median(q):.4f} min {min(q):.4f} max {max(q):.4f}')
for v in vs: print(f'{v}: median of sums ours {s.median(sums[v,r] for r in rounds):.3f} s, DuckDB {s.median(duck[v,r] for r in rounds):.3f} s')
for tag in ('1threads','16threads'):
    names=[]; per={}
    for v in ('sink','text'):
        for f in sorted(glob.glob(f'{d}/shapes-{tag}-{v}-round*.csv')):
            t={}
            for x in csv.DictReader(open(f)):
                if x['repetition']!='0': t.setdefault((x['query'],x['unchained']),[]).append(1000*float(x['seconds']))
            for (q,u),y in t.items():
                per.setdefault((q,v if u=='true' else 'duck-'+v),[]).append(s.median(y))
                if q not in names: names.append(q)
    print(tag,'per-round medians in ms, extension')
    for q in names:
        a,b=per[q,'sink'],per[q,'text']
        print(f"  {q:27} sink {'/'.join(f'{x:.0f}' for x in a)}  text {'/'.join(f'{x:.0f}' for x in b)}  change {100*(s.median(b)/s.median(a)-1):+.1f}%  all faster {max(b)<min(a)}")
