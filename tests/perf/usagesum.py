"""Summarise VKU/VKS/VKP/VKD lines (bridge/vk_usage.hpp) of a scripted run.  usage: usagesum.py LOG"""
import re,sys,collections
from timeline import load
if len(sys.argv)!=2:raise SystemExit("Usage: usagesum.py LOG")
t,marks,frame_rows=load(sys.argv[1])
a0,b0=marks[0][1],marks[-1][1]
def step(ts):
    if ts<a0:return 'before'
    for (n,a),(_,b) in zip(marks,marks[1:]):
        if a<=ts<b:return n
    return 'after'
calls=collections.defaultdict(collections.Counter)
for m in re.finditer(r'^VKU (\d+) \d+ render_service (.*)$',t,re.M):
    s=step(int(m[1])-1000000)   # a line reports the two seconds before it
    for item in m[2].split(','):
        k,_,v=item.rpartition(':')
        if v.isdigit():calls[s][k]+=int(v)
allc=collections.Counter()
for s,c in calls.items():allc.update(c)
work=collections.Counter()
for s,c in calls.items():
    if s not in('before','after'):work.update(c)
if not work:raise SystemExit("Missing VKU records. Run with HR_VK_USAGE=1.")
print("Approximate call counts by interval midpoint. Counts are for the system renderer.")
names=[k for k in allc if not k.startswith('#')]
dev=[k for k in names if not k.endswith('@instance')]
print('distinct functions called:',len([k for k in names if allc[k]]),'(device path',len([k for k in dev if allc[k]]),')  reported:',len(names))
frames=len(frame_rows)
print('during the workload: frames',frames,' calls',sum(v for k,v in work.items() if not k.startswith('#')))
print('\ncalls during the workload, by function (per submitted frame):')
for k,v in sorted(((k,v) for k,v in work.items() if not k.startswith('#')),key=lambda kv:-kv[1])[:45]:
    print(f'  {v:8d}  {v/frames:7.1f}  {k}')
called=sorted(k for k in names if allc[k])
print('\nall functions called at least once in the session:')
print('  '+' '.join(called))
print('\nrender passes during the workload:',work['vkCmdBeginRenderPass']+work.get('vkCmdBeginRenderPass2',0)+work.get('vkCmdBeginRenderPass2KHR',0),
      ' pixels covered per frame: %.1f M'%(work['#passPixels']/frames/1e6),' (a 1512x950 window is 1.44 M)')
sizes=sorted(((v,k[6:]) for k,v in work.items() if k.startswith('#pass_')),reverse=True)
print('  by size:',', '.join(f'{k} x{v}' for v,k in sizes[:14]))
print('\nper step: draws, render passes, pipelines made, shader modules made, image-to-buffer copies')
for n,_ in marks[:-1]:
    c=calls[n]
    print(f'  {n:8s} draw {c["vkCmdDraw"]:6d} indexed {c["vkCmdDrawIndexed"]:5d} passes {c["vkCmdBeginRenderPass"]+c.get("vkCmdBeginRenderPass2",0):5d} pipelines {c["vkCreateGraphicsPipelines"]:4d} modules {c["vkCreateShaderModule"]:4d} '
          f'img>buf {c["vkCmdCopyImageToBuffer"]:4d} buf>img {c["vkCmdCopyBufferToImage"]:4d} blit {c["vkCmdBlitImage"]+c.get("vkCmdBlitImage2",0):4d} huaweiBlur {c["vkCmdDrawImageEffectHUAWEI"]:4d} submit {c["vkQueueSubmit"]:5d}')
mods=re.findall(r'^VKS (\d+) \d+ render_service hash=(\w+) bytes=(\d+)',t,re.M)
print('\nshader modules (distinct fingerprints):',len(mods),' total bytes',sum(int(x[2]) for x in mods),' largest',max((int(x[2]) for x in mods),default=0),' made during the workload:',sum(1 for x in mods if a0<=int(x[0])<b0))
pipes={}
for m in re.finditer(r'^VKP (\d+) \d+ render_service id=(\d+) (.*)$',t,re.M):pipes[int(m[2])]=(int(m[1]),m[3])
print('pipeline states (distinct):',len(pipes),' first seen during the workload:',sum(1 for ts,_ in pipes.values() if a0<=ts<b0))
def field(s,name):
    m=re.search(name+r'=(\S+)',s);return m[1] if m else '-'
for name in('topo','bindings','attrs','targets','logic','depth','stencil','cull','poly','samples','other','subpass'):
    c=collections.Counter(field(s,name) for _,s in pipes.values())
    print(f'  {name:9s}',dict(c.most_common(8)))
c=collections.Counter(re.search(r'blend=(\S+)',s)[1] if 'blend=' in s else '-' for _,s in pipes.values())
print('  blend     ',dict(c.most_common(10)))
c=collections.Counter(field(s,'mask') for _,s in pipes.values());print('  mask      ',dict(c))
c=collections.Counter(re.search(r'dynamic=(\S+)',s)[1] if 'dynamic=' in s else '-' for _,s in pipes.values());print('  dynamic   ',dict(c.most_common(5)))
print('  vertex shaders',len({field(s,'vs') for _,s in pipes.values()}),' fragment shaders',len({field(s,'fs') for _,s in pipes.values()}),
      ' pairs',len({(field(s,'vs'),field(s,'fs')) for _,s in pipes.values()}))
draws=collections.Counter();inst=collections.Counter();verts=collections.Counter()
for m in re.finditer(r'^VKD (\d+) \d+ render_service (.*)$',t,re.M):
    if not a0<=int(m[1])-1000000<b0:continue
    for item in m[2].split(','):
        p=item.split(':')
        if len(p)==4:draws[int(p[0])]+=int(p[1]);inst[int(p[0])]+=int(p[2]);verts[int(p[0])]+=int(p[3])
tot=sum(draws.values())
print(f'\ndraws during the workload by pipeline state: {tot} draws through {len(draws)} states')
if not tot:raise SystemExit("No VKD draws in this workload.")
pairs=collections.Counter()
for i,v in draws.items():
    s=pipes.get(i,(0,'vs=? fs=?'))[1];pairs[(field(s,'vs'),field(s,'fs'))]+=v
for n in(5,10,20,40):
    print(f'  top {n} states cover {100*sum(v for _,v in draws.most_common(n))/tot:.0f}% of draws; top {n} shader pairs {100*sum(v for _,v in pairs.most_common(n))/tot:.0f}%')
print('  shader pairs in use:',len(pairs))
for i,v in draws.most_common(8):
    s=pipes.get(i,(0,'(made another way)'))[1]
    print(f'  {v:6d} draws ({inst[i]} instanced, {verts[i]/max(1,v):.0f} vertices each)  {s[:150]}')
