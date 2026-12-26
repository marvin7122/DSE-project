# Tables of E092. Usage: eval092.py <dir with shapes-*.csv and both-*.csv>
import csv,glob,statistics as s,sys
d=sys.argv[1]
def rounds(tag,v):
    per={}
    for f in sorted(glob.glob(f'{d}/shapes-{tag}-{v}-round*.csv')):
        t={}
        for x in csv.DictReader(open(f)):
            if x['repetition']!='0' and x['unchained']=='true': t.setdefault(x['query'],[]).append(1000*float(x['seconds']))
        for q,y in t.items(): per.setdefault(q,[]).append(s.median(y))
    return per
one={v:rounds('1threads',v) for v in ('sink','text','stable','stable-text','aligned','aligned-text')}
many={v:rounds('16threads',v) for v in ('sink','stable','aligned')}
names=list(one['sink'])
text_shapes=('sparse_text','dense_three_columns')
def m(x): return s.median(x)
print('1 thread: per-round medians')
for q in names:
    print(f'  {q:27}',' | '.join(f"{v} {'/'.join(f'{x:.0f}' for x in one[v][q])}" for v in one))
print('16 threads: per-round medians')
for q in names:
    print(f'  {q:27}',' | '.join(f"{v} {'/'.join(f'{x:.0f}' for x in many[v][q])}" for v in many))
print('1 thread: X-text against X in % (sink, stable, aligned)')
largest={v:0 for v in ('sink','stable','aligned')}
for q in names:
    out=[]
    for v,w in (('sink','text'),('stable','stable-text'),('aligned','aligned-text')):
        c=100*(m(one[w][q])/m(one[v][q])-1); out.append(c)
        if q not in text_shapes: largest[v]=max(largest[v],abs(c))
    print(f'  {q:27}',' '.join(f'{c:+6.1f}' for c in out))
print('  largest without the text shapes:',{k:round(v,1) for k,v in largest.items()})
for tag,data in (('1 thread',one),('16 threads',many)):
    print(f'{tag}: ms sink, stable, aligned; change against sink in %')
    for q in names:
        a,b,c=(m(data[v][q]) for v in ('sink','stable','aligned'))
        print(f'  {q:27} {a:6.0f} {b:6.0f} {c:6.0f}  {100*(b/a-1):+6.1f} {100*(c/a-1):+6.1f}')
vs=('control','sink','stable','aligned'); sums={}
n=len(glob.glob(f'{d}/both-16threads-sink-round*.csv'))
for r in range(1,n+1):
    for v in vs:
        t={}
        for x in csv.DictReader(open(f'{d}/both-16threads-{v}-round{r}.csv')):
            if x['repetition']!='0' and x['unchained']=='true': t.setdefault(x['query'],[]).append(float(x['seconds']))
        sums[v,r]=sum(m(y) for y in t.values())
for v in ('control','stable','aligned'):
    q=[sums[v,r]/sums['sink',r] for r in range(1,n+1)]
    print(f'TPC-H {v}/sink: {n} rounds, median {m(q):.4f} min {min(q):.4f} max {max(q):.4f}')
for v in vs: print(f'TPC-H {v}: median of sums {m(sums[v,r] for r in range(1,n+1)):.3f} s')
