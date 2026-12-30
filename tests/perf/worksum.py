"""Per-step summary of a scripted run (WORK markers, PACE frames, PROF thread CPU, PCS module samples).
usage: worksum.py LOG [LOG...]"""
import re,sys,collections
def pct(v,p):
    v=sorted(v);return v[min(len(v)-1,int(p*len(v)))] if v else 0
def load(path):
    t=open(path,errors='replace').read()
    marks=[(m[1],int(m[2])) for m in re.finditer(r'^WORK (\S+) (\d+)',t,re.M)]
    frames=[(int(a),int(b)) for a,b in re.findall(r'^PACE \d+ (\d+) (\d+) \d+ \d+',t,re.M)]
    prof=[]
    for m in re.finditer(r'^PROF (\d+) rs=([\d.]+) dd=([\d.]+) top=(\S*) dtop=',t,re.M):
        th=collections.Counter()
        for item in filter(None,m[4].split(',')):
            k,_,v=item.rpartition(':')
            try:th[re.sub(r'[-_:]?\d+$','',k)]+=float(v)
            except ValueError:pass
        prof.append((int(m[1]),float(m[3]),th))
    pcs=[];cur=None
    for line in t.splitlines():
        m=re.match(r'PCS (\d+) \d+ render_service n=(\d+) mods=(\S*)',line)
        if m:
            row=collections.Counter()
            for item in m[3].split(','):
                k,_,v=item.rpartition(':')
                if v.isdigit():row[k]+=int(v)
            pcs.append((int(m[1]),int(m[2]),row))
    return marks,frames,prof,pcs
def group(name):
    if name.startswith('libLLVM'):return 'LLVM compile'
    if name=='libvulkan_lvp.so':return 'lavapipe'
    if name=='[compiled]':return 'compiled shaders'
    if 'musl' in name or name.startswith('libc'):return 'libc'
    if name=='runtime':return 'msh runtime'
    if name in('vulkan.msh.so','libhr-lavapipe.so'):return 'our wrapper'
    return 'HarmonyOS libs'
for path in sys.argv[1:]:
    marks,frames,prof,pcs=load(path)
    print('==',path.split('/')[-1])
    print(f'{"step":9s}{"frames":>7s}{"fps":>6s}{"med":>6s}{"p95":>6s}{">50ms":>6s}{"stall_s":>8s} | {"RSUni":>6s}{"llvmp":>6s}{"dd":>6s} cpu-s')
    total=collections.Counter()
    for (name,a),(_,b) in zip(marks,marks[1:]):
        fs=[f for f in frames if a<=f[0]<b]
        iv=[y[0]-x[0] for x,y in zip(fs,fs[1:])]
        act=[g for g in iv if g<400000]
        th=collections.Counter();dd=0
        for ts,d,row in prof:
            if a<ts<=b:th.update(row);dd+=d
        slow=[g for g in act if g>=50000]
        print(f'{name:9s}{len(fs):7d}{len(fs)/((b-a)/1e6):6.1f}{pct(act,.5)/1000:6.1f}{pct(act,.95)/1000:6.1f}{len(slow):6d}{sum(slow)/1e6:8.2f} | '
              f'{th["RSUniRenderThre"]/1000:6.2f}{th["llvmpipe"]/1000:6.2f}{dd/1000:6.2f}')
    a,b=marks[0][1],marks[-1][1]
    mods=collections.Counter();n=0
    for ts,c,row in pcs:
        if a<ts<=b+2500000:
            n+=c
            for k,v in row.items():mods[group(k)]+=v
    listed=sum(mods.values())
    print('render thread by module over the run (10 ms samples):',n,' '+', '.join(f'{k} {100*v/max(1,n):.0f}%' for k,v in mods.most_common())+f', unlisted {100*(n-listed)/max(1,n):.0f}%')
