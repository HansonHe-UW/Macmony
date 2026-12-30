"""Approximate module time on the most frequently sampled thread (2 ms samples).
usage: execsum.py LOG..."""
import re,sys,collections
from timeline import load
def kind(place):
    m=place.split('+')[0]
    if m.startswith('libLLVM'):return 'LLVM'
    if m=='libvulkan_lvp.so':return 'lavapipe'
    if m=='[compiled]':return 'shader code'
    if 'musl' in m or m=='libdfmalloc.z.so':return 'libc/malloc'
    return 'other'
if len(sys.argv)<2:raise SystemExit("Usage: execsum.py LOG ...")
for path in sys.argv[1:]:
    t,marks,_=load(path)
    raw=re.findall(r'^PCR (\d+) (\d+) (\S+) \S+ (\d+)',t,re.M)
    run=[(int(a),tid,p) for a,tid,p,nr in raw if marks[0][1]<=int(a)<marks[-1][1]]
    if not run:raise SystemExit("Missing PCR records. Enable HR_PROF=1 in a build with profiling support.")
    # A wall-clock sampler cannot reliably tell CPU time from sleep.
    tid=collections.Counter(r[1] for r in run).most_common(1)[0][0]
    print('==',path.split('/')[-1],'most sampled thread',tid,'(2 ms estimate, repeated locations filtered)')
    cols=['LLVM','lavapipe','shader code','libc/malloc','other']
    print(f'{"step":9s}{"sampled ms":>11s}'+''.join(f'{c:>13s}' for c in cols))
    tot=collections.Counter()
    for (name,a),(_,b) in zip(marks,marks[1:]):
        c=collections.Counter(kind(p) for ts,td,p in run if td==tid and a<=ts<b)
        tot.update(c)
        print(f'{name:9s}{2*sum(c.values()):11d}'+''.join(f'{2*c[k]:13d}' for k in cols))
    print(f'{"all":9s}{2*sum(tot.values()):11d}'+''.join(f'{2*tot[k]:13d}' for k in cols))
