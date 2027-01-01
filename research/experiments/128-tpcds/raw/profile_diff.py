# E128: per query the functions whose cycles differ most between ours and DuckDB (1 thread).
# Usage, in prof/report: profile_diff.py <query number>...
import re, sys, collections
def load(p):
    c=collections.Counter(); cur=''
    for l in open(p, errors='replace'):
        if l.startswith('# Samples'): cur=l
        elif "'cycles" in cur:
            n,s=l.split(None,1); c[s.strip()]+=int(n)
    return c
def short(s):
    s=s.replace('duckdb::','').replace('(anonymous namespace)::','').replace('unsigned long','u64')
    s=re.sub(r'<.*','',s) if 'dse' not in s else re.sub(r'<[^<>]*(<[^<>]*(<[^<>]*>)?[^<>]*>)?[^<>]*>','<>',s)
    return s[:80]
for q in sys.argv[1:]:
    a=load(f'tpcds{q}-ours-1.txt'); b=load(f'tpcds{q}-duckdb-1.txt')
    A=collections.Counter(); B=collections.Counter()
    for k,v in a.items(): A[short(k)]+=v
    for k,v in b.items(): B[short(k)]+=v
    tb=sum(B.values())
    print(f'=== q{q}: ours/duckdb cycles {sum(A.values())/tb:.3f}')
    keys=sorted(set(A)|set(B), key=lambda k:-abs(A[k]-B[k]))[:9]
    for k in keys: print(f'  {100*A[k]/sum(A.values()):5.1f}% ours {100*B[k]/tb:5.1f}% duck  diff {100*(A[k]-B[k])/tb:+5.1f}  {k}')
    print('  top ours dse:', [(short(k)[:70], round(100*v/sum(a.values()),1)) for k,v in a.most_common() if 'dse::' in k][:4])
