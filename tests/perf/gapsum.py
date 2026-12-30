"""Slow frames split by whether the renderer was busy during them.  usage: gapsum.py LOG..."""
import re,sys,collections,bisect
from timeline import load, intervals
from pathlib import Path

def cpu_samples(t):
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
    return prof
def cpu(prof,times,a,b):
    rs=ex=ra=0
    i=bisect.bisect_left(times,a)
    while i<len(prof) and prof[i][0]-50000<b:
        t,r,e,l=prof[i];s=t-50000
        part=max(0,min(b,t)-max(a,s))/50000
        rs+=r*part;ex+=e*part;ra+=l*part;i+=1
    return rs,ex,ra
if len(sys.argv)<2:raise SystemExit("Usage: gapsum.py LOG ...")
print("All gaps >=50 ms, including idle time. Busy requires at least 0.8 CPU cores of renderer time.")
print(f'{"run":12s}{"step":8s}{"slow":>5s}{"slow_s":>7s} | {"busy":>5s}{"busy_s":>7s}{"  of it: exec-thread / raster cpu-s":34s} | {"low":>5s}{"low_s":>7s}')
for path in sys.argv[1:]:
    text,marks,frames=load(path)
    prof=cpu_samples(text)
    if not prof:raise SystemExit("Missing PROF records. Enable HR_PROF=1.")
    times=[p[0] for p in prof]
    tot=[0]*8
    for (name,a),(_,b) in zip(marks,marks[1:]):
        gaps=[(y-x,x,y) for x,y in intervals(frames,a,b) if y-x>=50_000]
        busy=[];idle=[];ex=ra=0
        for g,x,y in gaps:
            rs,e,l=cpu(prof,times,x,y)
            if rs*1000>=0.8*g:busy.append(g);ex+=e;ra+=l
            else:idle.append(g)
        row=[len(gaps),sum(g for g,_,_ in gaps)/1e6,len(busy),sum(busy)/1e6,ex/1000,ra/1000,len(idle),sum(idle)/1e6]
        tot=[x+y for x,y in zip(tot,row)]
        print(f'{Path(path).stem:12s}{name:8s}{row[0]:5d}{row[1]:7.2f} | {row[2]:5d}{row[3]:7.2f}{row[4]:12.2f} /{row[5]:6.2f}{"":14s} | {row[6]:5d}{row[7]:7.2f}')
    print(f'{Path(path).stem:12s}{"ALL":8s}{tot[0]:5d}{tot[1]:7.2f} | {tot[2]:5d}{tot[3]:7.2f}{tot[4]:12.2f} /{tot[5]:6.2f}{"":14s} | {tot[6]:5d}{tot[7]:7.2f}')
