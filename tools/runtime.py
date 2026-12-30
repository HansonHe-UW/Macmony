"""Build the guest runtime against the call list and entry used at install time."""
from pathlib import Path
import shutil,subprocess,tarfile
base=Path('upstream/Droidmony')
work=Path('build/host-runtime')
(work/'tools').mkdir(parents=True,exist_ok=True)
shutil.copyfile(base/'tools/env.sh',work/'tools/env.sh')
shutil.copytree(base/'runtime',work/'runtime',dirs_exist_ok=True)
p=work/'runtime/sys.cc'
src=p.read_text()
target='n=back(c,n-1); int l=strlen(g);'
assert src.count(target)==1
src=src.replace(target,'''// A host cwd equal to the virtual root is always "/" before mount aliases.
  if(n-1==rootlen+ns->rl && !memcmp(c,root,rootlen) && !memcmp(c+rootlen,ns->r,ns->rl)){
    c[0]='/';n=1;
  }else n=back(c,n-1);
  int l=strlen(g);''')
src=src.replace('y[i]=(u64)c; r=go(y); return true;',r'''y[i]=(u64)c; r=go(y);
  if(r<0 && pre(g,"system/lib64/")){static int seen; if(seen++<3)say("cwd %s resolves %s rc=%d\n",ns->r,c,r);}
  return true;''')
# In this virtual mount implementation, restore the base view when init returns
# from assembling a service sandbox. Leaving setns a no-op kept init in
# /mnt/sandbox/chipset, every service inherited that, and names without a leading slash (the firmware's
# own bootpath.json has "system/framework/resource.abc") were looked up there and not found.
target='case 51: case 97: case 268: case 161: case 162: return 0;'
assert src.count(target)==1
src=src.replace(target,'case 268: if((!x[1]||(x[1]&0x20000))&&(!ns||!ns->rl))sc(49,(u64)root); return 0; case 51: case 97: case 161: case 162: return 0;')
# HarmonyOS gives each app a file tree of its own, and none of them has /usr: the software Vulkan driver
# and what it needs lie in /usr/lib (guest/runtime/check.h), so apps, the desktop's own process and the
# web engine's GPU process found no driver at all ("Found no drivers" in hilog). The firmware has no
# /usr of its own, so that one folder is the same for every process.
target='char nb[560]; if(ns&&!((pre(g,root)'
assert src.count(target)==1
src=src.replace(target,'char nb[560]; if(ns&&!under(g,"/usr/lib",8)&&!((pre(g,root)')
p.write_text(src)
subprocess.run(['sh',str(work/'runtime/build.sh')],check=True)
with tarfile.open('build/install-root/opt/hr/msh.bin') as t:
    assert (work/'build/msh.entry').read_bytes().strip()==t.extractfile('numbers/entry').read().strip()
    assert (work/'runtime/calls.h').read_bytes()==t.extractfile('numbers/calls').read()
