"""Stage a single read-only ZIP and publish only after a second cold-boot check."""
from pathlib import Path
import argparse, os, fcntl, subprocess, shutil, tempfile, uuid, time, json, hashlib
from download import DEST, SIZE, NAME, main as fetch_release
# This digest identifies the firmware package used in testing.
# Verifying it does not authenticate the vendor's signing chain.
REFERENCE_DIGEST="e8f1756c61534db153b88d0c6a981abdd66e65e327f38705def04d2e92489209"
def digest_check(path):
    with path.open('rb') as f:
        digest=hashlib.file_digest(f,'sha256').hexdigest()
    if digest!=REFERENCE_DIGEST:raise ValueError("Unrecognized or damaged HAD-W24 update")
    return digest
BASE = DEST.parent/'Instances'
ROOT = Path(__file__).resolve().parents[1]
def require_room(available, required):
    if available < required: raise OSError(f"At least {required//10**9} GB free space needed")
def host(op, folder, source=None, executable=None):
    tool=executable or ROOT/'build/install-host'
    cmd=[tool, op, folder]
    if source:cmd.append(source)
    subprocess.run(cmd,cwd=ROOT,check=True)
def blank(out):
    if out.exists(): raise FileExistsError(out)
    exe=Path(shutil.which('mke2fs')).resolve()
    env=dict(os.environ)
    if (cfg:=exe.with_name("mke2fs.conf")).exists(): env['MKE2FS_CONFIG']=str(cfg)
    with out.open('xb') as f:f.truncate(32*1024**3)
    subprocess.run([exe,'-q','-F','-t','ext4','-L','HR_INSTANCE','-b','4096','-I','256',
                    '-m','1','-E','lazy_itable_init=1,lazy_journal_init=1',out],env=env,check=True)
def publish(stage,target):
    if target.exists(): raise FileExistsError(f"Instance exists: {target}")
    if not (stage/'verified.json').is_file(): raise ValueError("Missing verification")
    stage.rename(target)
def main():
    os.umask(0o077)
    parser=argparse.ArgumentParser()
    source=parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--local',type=Path)
    source.add_argument('--online',action='store_true')
    source.add_argument('--verify',action='store_true')
    a=parser.parse_args()
    BASE.mkdir(parents=True,exist_ok=True)
    target=BASE/'matebook'
    with (BASE/'.install.lock').open("a+") as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        if a.verify:
            host('VERIFY',target);return
        if target.exists(): raise FileExistsError('An instance already exists. Refusing to overwrite.')
        if a.online:fetch_release()
        src=(DEST/NAME if a.online else a.local).expanduser().resolve(strict=True)
        if not src.is_file() or src.stat().st_size!=SIZE: raise ValueError('Expected complete HAD-W24 7.0.0.105 ZIP')
        require_room(shutil.disk_usage(BASE).free,38_000_000_000)
        stage=BASE/('staging-'+uuid.uuid4().hex[:12])
        stage.mkdir()
        print('Staging',stage,flush=True)
        with tempfile.TemporaryDirectory(prefix='inbound-',dir=BASE) as d:
            # Only this directory is exported to the guest, and only read-only.
            inbound=Path(d)
            subprocess.run(['/bin/cp','-c',src,inbound/'update.zip'],check=True)
            digest=digest_check(inbound/'update.zip')
            blank(stage/'probe.img')
            host('CHECK',stage,inbound)
            host('INSTALL',stage,inbound)
        host('VERIFY',stage)
        (stage/'verified.json').write_text(json.dumps(dict(model="HAD-W24",version="7.0.0.105 SP10",
            source="online" if a.online else "local",sha256=digest,size=SIZE,installed=int(time.time())),indent=2)+'\n')
        publish(stage,target)
        print("READY",target)
if __name__=='__main__':main()
