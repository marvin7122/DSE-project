import json,csv,pathlib
qs='tpcds99 tpcds62 tpcds22 tpcds2 tpcds59 tpcds57 tpcds47 tpcds81 tpcds45 tpcds4 tpcds38 tpcds18 tpcds83 tpch10 tpcds13 tpch5 tpcds6 tpcds54'.split()
rows={(r['query'],r['join']):r for r in csv.DictReader(open('count.csv'))}
for q in qs:
    t=json.loads((pathlib.Path('countdata/count')/(q+'.json')).read_text())
    def walk(n):
        i=n.get('extra_info') or {}
        if 'E129' in i:
            r=rows.get((q,i['E129']))
            if r and 'VARCHAR' in r['build_columns']:
                p,b=n['children'][0],n['children'][1]
                est=lambda c:(c.get('extra_info') or {}).get('Estimated Cardinality')
                print(q,r['join'],'build',r['build_rows'],'matches',r['matches'],'probe_rows',p.get('intermediate_rows'),'est_probe',est(p),'est_out',i.get('Estimated Cardinality'))
        for c in n.get('children',[]): walk(c)
    for n in t['operator']: walk(n)
