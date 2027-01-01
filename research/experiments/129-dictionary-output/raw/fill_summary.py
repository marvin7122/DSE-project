import collections,statistics as s
d=collections.defaultdict(list); 
for l in open('fill.csv'):
    p=l.strip().split(',')
    if len(p)==8 and p[0].isdigit(): d[(int(p[3]),int(p[0]),int(p[1]),int(p[2]),p[5],p[4])].append(float(p[7]))
m=collections.defaultdict(list)
for k,v in d.items(): m[k[:5]].append(s.median(v[1:]))
print('threads,build_rows,matches,text_columns,packed11_ms,dictionary_ms')
for k in sorted({k[:4] for k in m}):
    a=s.median(m[k+('packed11',)]); b=s.median(m[k+('e129-n',)])
    print(*k, f'{a/1000:.2f}',f'{b/1000:.2f}', sep=',')
