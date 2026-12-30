"""Resume an exact MateBook Pro update from the upstream HTTPS source."""
import fcntl, hashlib, os, re, shutil, time, subprocess, tempfile
from concurrent.futures import ThreadPoolExecutor,as_completed
from pathlib import Path
URL='https://update.dbankcdn.com/download/data/pub_13/HWHOTA_hota_900_9/b3/v3/1T3Rl5lJSrmu4ysms3HOZw/full/update_full_base.zip'
SIZE=11960779168
CHUNK=16*1024*1024
DEST=Path.home()/'Library/Application Support/HarmonyRunner/Firmware'
NAME='HAD-W24_7.0.0.105_SP10.zip'
def fetch(start,end,tag=None):
    with tempfile.TemporaryDirectory(dir=DEST) as tmp:
        hdr=Path(tmp)/'response'
        cmd=['/usr/bin/curl','--disable','--proto','=https','-sSf','--max-time','90','--connect-timeout','12','--max-filesize',str(end-start+1),'-D',str(hdr),'--range',f'{start}-{end}']
        if tag: cmd+=['-H','If-Match: '+tag]
        for attempt in range(4):
            r=subprocess.run(cmd+[URL],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
            if not r.returncode:
                headers=hdr.read_text()
                got=re.search(r'(?im)^etag: *("[^"\r\n]+")',headers)
                if (len(r.stdout)==end-start+1 and got and
                    (not tag or tag==got[1]) and
                    re.search(rf'(?im)^content-range: *bytes {start}-{end}/{SIZE}$',headers)):
                    return r.stdout,got[1]
            time.sleep(1+attempt)
        raise ValueError(f'bad range {start}-{end}: {r.stderr[:100]}')
def main():
    os.umask(0o077);DEST.mkdir(exist_ok=True,parents=True)
    target=DEST/NAME
    if target.exists():
        if target.stat().st_size!=SIZE: raise ValueError('Unexpected existing file')
        print("Already present",target);return
    partial=target.with_suffix('.part')
    journal=target.with_suffix('.ranges')
    _,etag=fetch(SIZE-64,SIZE-1)
    if shutil.disk_usage(DEST).free < 25_000_000_000 + (0 if partial.exists() else SIZE):
        raise ValueError("Insufficient free space")
    with open(partial,'a+b') as guard:
        fcntl.flock(guard,fcntl.LOCK_EX|fcntl.LOCK_NB)
        with open(partial,'r+b',buffering=0) as out:
            if journal.exists():
                saved=journal.read_text().splitlines()
                if not saved or saved[0]!=etag: raise ValueError("Upstream object changed; retained partial")
            else:
                journal.write_text(etag+'\n');saved=[etag]
            done={}
            for line in saved[1:]:
                if not re.fullmatch(r'\d+ [0-9a-f]{64}',line):continue
                start,sha=line.split();start=int(start)
                if start in range(0,SIZE,CHUNK):
                    if hashlib.sha256(os.pread(out.fileno(),min(CHUNK,SIZE-start),start)).hexdigest()==sha:done[start]=sha
            chunks=range(0,SIZE,CHUNK)
            def part(start):
                end=min(start+CHUNK,SIZE)-1
                data,_=fetch(start,end,etag)
                if os.pwrite(out.fileno(),data,start)!=len(data):raise IOError("short write")
                return start,hashlib.sha256(data).hexdigest()
            print('Source',etag,'resume',len(done),'/',len(chunks),flush=True)
            with journal.open('a') as log,ThreadPoolExecutor(max_workers=8) as pool:
                works=[pool.submit(part,start) for start in chunks if start not in done]
                try:
                    for task in as_completed(works):
                        start,digest=task.result()
                        done[start]=digest
                        print(start,digest,file=log,flush=True)
                        if len(done)%25==0: print(f'{len(done)}/{len(chunks)} chunks',flush=True)
                except BaseException:
                    for work in works: work.cancel()
                    raise
            os.fsync(out.fileno())
            if len(done)!=len(chunks) or partial.stat().st_size!=SIZE: raise ValueError('Incomplete')
            out.seek(0)
            for start in chunks:
                if hashlib.sha256(out.read(CHUNK)).hexdigest()!=done[start]:raise IOError('Readback failed')
        if target.exists():raise FileExistsError(target)
        partial.rename(target)
        print("Transfer verified",target,flush=True)
if __name__=='__main__': main()
