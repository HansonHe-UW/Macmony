"""Import only the ARM64 musl/Vulkan runtime and headers; no apk scripts run."""
from pathlib import Path, PurePosixPath
import base64, hashlib, os, tarfile, zlib, subprocess, json, sys, concurrent.futures
cache=Path("build/apks")
url="https://dl-cdn.alpinelinux.org/alpine/v3.22/main/aarch64/"
index=cache/"main.tgz"
lock=Path("tools/mesa.lock")
def download(name,target):
    tmp=target.with_suffix(".part")
    subprocess.run(["curl","-fLsS","--retry","2","--max-time","120",url+name,"-o",tmp],check=True)
    tmp.rename(target)
def select():
    if not index.exists(): download("APKINDEX.tar.gz",index)
    with tarfile.open(index) as f: raw=f.extractfile('APKINDEX').read().decode()
    entries={}; provide={}
    for part in raw.split("\n\n"):
        fields=dict(item.split(":",1) for item in part.splitlines() if ":" in item)
        if "P" not in fields: continue
        entries[fields["P"]]=fields
        for key in fields.get('p','').split():
            if key.startswith('so:'): provide[key.split("=")[0]]=fields["P"]
    pending=['mesa-vulkan-swrast','vulkan-loader','vulkan-headers','musl']
    result={}
    while pending:
        pkg=pending.pop()
        e=entries[pkg]; key=pkg+'-'+e['V']+'.apk'
        if key in result: continue
        result[key]=e['C']
        for dep in e.get('D','').split():
            if dep.startswith("so:"): pending.append(provide[dep])
    return dict(sorted(result.items()))
def unpack_verify(item):
    name,ck=item
    if not name.endswith(".apk") or "/" in name: raise ValueError(name)
    path=cache/name
    if not path.exists(): download(name,path)
    blob=path.read_bytes()
    # Alpine v2's APKINDEX checksum covers the compressed control member.
    sig=zlib.decompressobj(31); sig.decompress(blob)
    control=zlib.decompressobj(31); metadata=control.decompress(sig.unused_data)
    control_bytes=sig.unused_data[:-len(control.unused_data)]
    if "Q1"+base64.b64encode(hashlib.sha1(control_bytes).digest()).decode()!=ck:
        raise ValueError(name+" control checksum mismatch")
    if b"datahash = "+hashlib.sha256(control.unused_data).hexdigest().encode() not in metadata:
        raise ValueError(name+" payload mismatch")
    return name,hashlib.sha256(blob).hexdigest()
if __name__=="__main__":
    cache.mkdir(parents=True, exist_ok=True)
    hashes=json.loads(lock.read_text()) if lock.exists() else None
    if hashes is None:
        planned=select()
        print("Resolving",len(planned),"packages:",list(planned),flush=True)
        if "--list" in sys.argv: sys.exit(0)
        with concurrent.futures.ThreadPoolExecutor(5) as pool:
            hashes=dict(pool.map(unpack_verify,planned.items()))
        lock.write_text(json.dumps(hashes,indent=2)+"\n")
    root=Path("build/root")
    for name,checksum in hashes.items():
        if not name.endswith(".apk") or "/" in name: raise ValueError(name)
        p=cache/name
        if not p.exists(): download(name,p)
        if hashlib.sha256(p.read_bytes()).hexdigest()!=checksum: raise ValueError(name)
        with tarfile.open(p) as f:
            for m in f:
                path=PurePosixPath(m.name)
                if path.is_absolute() or '..' in path.parts: continue
                inc=m.name.startswith(('usr/include/vulkan/','usr/include/vk_video/'))
                if not inc and not (m.name.startswith(('usr/lib/','lib/')) and '.so' in m.name or m.name.startswith('usr/share/vulkan/icd.d/')): continue
                dest=(Path("build/sysroot") if inc else root)/path
                if not (m.isfile() or m.issym() or m.islnk()): continue
                dest.parent.mkdir(parents=True,exist_ok=True)
                if dest.is_symlink(): dest.unlink()
                if m.issym():
                    if not (dest.parent/m.linkname).resolve().is_relative_to(root.resolve()): raise ValueError(m.linkname)
                    dest.symlink_to(m.linkname)
                else:
                    dest.write_bytes(f.extractfile(m).read())
                    dest.chmod(0o755 if m.mode & 0o111 else 0o644)
    print("Imported",len(hashes),"packages")
