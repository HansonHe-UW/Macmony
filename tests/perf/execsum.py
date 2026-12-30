"""Per step: what the driver's command-execution thread spends its running time on (2 ms samples).
usage: execsum.py LOG..."""
import re,sys,collections
def kind(place):
    m=place.split('+')[0]
    if m.startswith('libLLVM'):return 'LLVM'
    if m=='libvulkan_lvp.so':return 'lavapipe'
    if m=='[compiled]':return 'shader code'
    if 'musl' in m or m=='libdfmalloc.z.so':return 'libc/malloc'
    return 'other'
for path in sys.argv[1:]:
    t=open(path,errors='replace').read()
    marks=[(m[1],int(m[2])) for m in re.finditer(r'WORK (\S+) (\d+)',t)]
    raw=re.findall(r'^PCR (\d+) (\d+) (\S+) \S+ (\d+)',t,re.M)
    run=[(int(a),tid,p) for a,tid,p,nr in raw if p not in('runtime+12f1c','runtime+12f20')]
    tid=collections.Counter(r[1] for r in run).most_common(1)[0][0]
    print('==',path.split('/')[-1],'execution thread',tid)
    cols=['LLVM','lavapipe','shader code','libc/malloc','other']
    print(f'{"step":9s}{"running ms":>11s}'+''.join(f'{c:>13s}' for c in cols))
    tot=collections.Counter()
    for (name,a),(_,b) in zip(marks,marks[1:]):
        c=collections.Counter(kind(p) for ts,td,p in run if td==tid and a<=ts<b)
        tot.update(c)
        print(f'{name:9s}{2*sum(c.values()):11d}'+''.join(f'{2*c[k]:13d}' for k in cols))
    print(f'{"all":9s}{2*sum(tot.values()):11d}'+''.join(f'{2*tot[k]:13d}' for k in cols))
