"""Slow frames split by whether the renderer was busy during them.  usage: gapsum.py LOG..."""
import re,sys,collections,bisect
def load(path):
    t=open(path,errors='replace').read()
    marks=[(m[1],int(m[2])) for m in re.finditer(r'WORK (\S+) (\d+)',t)]
    frames=[int(a) for a in re.findall(r'^PACE \d+ (\d+) \d+ \d+ \d+',t,re.M)]
    prof=[]
    for m in re.finditer(r'^PROF (\d+) rs=([\d.]+) dd=([\d.]+) top=(\S*) dtop=',t,re.M):
        ex=0;ra=0
        for item in filter(None,m[4].split(',')):
            k,_,v=item.rpartition(':')
            try:v=float(v)
            except ValueError:continue
            if k.startswith('llvmpipe'):ra+=v
            elif k.startswith('RSUniRender'):ex+=v
        prof.append((int(m[1]),float(m[2]),ex,ra))
    return marks,frames,prof
def cpu(prof,times,a,b):
    rs=ex=ra=0
    i=bisect.bisect_left(times,a)
    while i<len(prof) and prof[i][0]-50000<b:
        t,r,e,l=prof[i];s=t-50000
        part=max(0,min(b,t)-max(a,s))/50000
        rs+=r*part;ex+=e*part;ra+=l*part;i+=1
    return rs,ex,ra
print(f'{"run":12s}{"step":8s}{"slow":>5s}{"slow_s":>7s} | {"busy":>5s}{"busy_s":>7s}{"  of it: exec-thread / raster cpu-s":34s} | {"idle":>5s}{"idle_s":>7s}')
for path in sys.argv[1:]:
    marks,frames,prof=load(path);times=[p[0] for p in prof]
    tot=[0]*8
    for (name,a),(_,b) in zip(marks,marks[1:]):
        if name.startswith('scroll'):continue
        fs=[f for f in frames if a<=f<b]
        gaps=[(y-x,x,y) for x,y in zip(fs,fs[1:]) if 50000<=y-x<400000]
        busy=[];idle=[];ex=ra=0
        for g,x,y in gaps:
            rs,e,l=cpu(prof,times,x,y)
            if rs*1000>=0.8*g:busy.append(g);ex+=e;ra+=l
            else:idle.append(g)
        row=[len(gaps),sum(g for g,_,_ in gaps)/1e6,len(busy),sum(busy)/1e6,ex/1000,ra/1000,len(idle),sum(idle)/1e6]
        tot=[x+y for x,y in zip(tot,row)]
        print(f'{path.split("/")[-1][5:-4]:12s}{name:8s}{row[0]:5d}{row[1]:7.2f} | {row[2]:5d}{row[3]:7.2f}{row[4]:12.2f} /{row[5]:6.2f}{"":14s} | {row[6]:5d}{row[7]:7.2f}')
    print(f'{path.split("/")[-1][5:-4]:12s}{"ALL":8s}{tot[0]:5d}{tot[1]:7.2f} | {tot[2]:5d}{tot[3]:7.2f}{tot[4]:12.2f} /{tot[5]:6.2f}{"":14s} | {tot[6]:5d}{tot[7]:7.2f}')
