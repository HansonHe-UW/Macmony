"""Create a portable source-only snapshot. Never include VMs or private storage."""
from pathlib import Path
import hashlib, zipfile
base=Path(__file__).resolve().parents[1]
targets={'README.md','README.zh-CN.md','LICENSE','.gitignore',
         'docs/assets/english.svg','docs/assets/zh-CN.svg'}
dirs=['macos','tools','tests','bridge','guest','installer','docs','patches']
suffixes={'.kt','.swift','.c','.cpp','.h','.hpp','.inc','.S','.comp','.md','.sh','.entitlements','.py','.lock','.txt','.patch'}
def files():
    for f in sorted(targets):
        yield base/f
    for folder in dirs:
        for f in sorted((base/folder).rglob('*')):
            if f.suffix in suffixes and not f.is_symlink() and f.is_file() and '__pycache__' not in f.parts:
                yield f
def build():
    dest=base/'build'/'HarmonyRunner-source.zip'
    entries=list(files())
    assert all(f.stat().st_size<200000 and f.resolve().is_relative_to(base) for f in entries)
    hashes=[]
    with zipfile.ZipFile(dest,'w',zipfile.ZIP_DEFLATED) as z:
        for f in entries:
            name=f.relative_to(base).as_posix()
            z.write(f,'HarmonyRunner/'+name)
            hashes.append(hashlib.sha256(f.read_bytes()).hexdigest()+'  '+name)
        z.writestr('HarmonyRunner/SHA256SUMS','\n'.join(hashes)+'\n')
    with zipfile.ZipFile(dest) as z:
        assert z.testzip() is None and len(z.namelist())==len(entries)+1
    print(len(entries),'source files',dest)
if __name__=='__main__':build()
