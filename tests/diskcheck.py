"""Check the published metadata and serial logs. No virtual disk access."""
from pathlib import Path
import sys,json,re
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"installer"))
from instance import BASE, REFERENCE_DIGEST, digest_check
from download import SIZE,DEST,NAME
def main():
    meta=json.loads((BASE/"matebook"/"verified.json").read_text())
    if (meta['model'],meta['version'],meta['size'])!=("HAD-W24","7.0.0.105 SP10",SIZE): raise ValueError(meta)
    if meta.get("sha256",REFERENCE_DIGEST)!=REFERENCE_DIGEST: raise ValueError("digest")
    data=BASE/'matebook'
    install=next(data.glob('install-*.log')).read_text()
    parts=re.findall(r'^PARTITION (\w+) bytes=(\d+) sha256=match$',install,re.M)
    expected={'system','chip_prod','sys_prod','cust','vendor','updater_ramdisk_a'}
    if {n for n,b in parts}!=expected or 'COMMIT OK' not in install: raise ValueError("incomplete installation")
    if not any('INSTANCE verified' in f.read_text() and 'Power down' in f.read_text() for f in data.glob('verify-*.log')):
        raise ValueError("cold boot verification missing")
    if '--zip' in sys.argv: print('ZIP',digest_check(DEST/NAME))
    print("OK",meta["model"],meta["version"],"checked partitions:",len(parts))
if __name__=="__main__":main()
