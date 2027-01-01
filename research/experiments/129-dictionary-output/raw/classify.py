# E129: the go rule on judge files: "slower" = the whole 95 % interval above +2 %, "open" = only its upper limit above
# +2 %, else "passed". Usage: classify.py <judge file>...
import sys, collections
for path in sys.argv[1:]:
    rows = []
    for line in open(path):
        f = line.split()
        if len(f) >= 9 and f[0].isdigit():
            v, lo, hi = (float(x.rstrip('%')) for x in f[4:7])
            rows.append((int(f[0]), f[1], v, lo, hi))
    for t in (1, 16):
        r = [x for x in rows if x[0] == t]
        slower = sorted([x for x in r if x[3] > 2], key=lambda x: -x[2])
        opened = [x for x in r if x[3] <= 2 < x[4]]
        faster = [x for x in r if x[4] < -2]
        print(f'{path} threads {t}: {len(r)} queries, passed {len(r) - len(slower) - len(opened)}, open {len(opened)}, '
              f'slower {len(slower)}, faster by more than 2 % {len(faster)}')
        if slower:
            print('  slower: ' + ', '.join(f'{x[1]} {x[2]:+.1f} ({x[3]:+.1f} to {x[4]:+.1f})' for x in slower))
