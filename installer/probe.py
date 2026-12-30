"""Invoke only the isolated driver test, with a disposable APFS clone."""
from instance import BASE, host
import sys,subprocess,tempfile,os,shutil,fcntl
from pathlib import Path

def main():
    os.umask(0o077)
    src=BASE/'matebook'
    if not (src/'verified.json').is_file():raise ValueError("No verified instance")
    guard=(BASE/"lab.lock").open("a+")
    fcntl.flock(guard,fcntl.LOCK_EX|fcntl.LOCK_NB)
    scratch=BASE/'probes'
    scratch.mkdir(exist_ok=True)
    got_pixels=False
    with tempfile.TemporaryDirectory(prefix='driver-',dir=scratch) as tmp:
        dest=Path(tmp)
        subprocess.run(['/bin/cp','-c',src/'probe.img',dest/'probe.img'],check=True)
        try:
            host("BOOT" if "--boot" in sys.argv else "PROBE",dest)
            if "--repeat" in sys.argv and "--boot" in sys.argv:
                first=next(dest.glob("boot-*.log")).read_text(errors="ignore")
                if "SceneBoard exits" in first:
                    print("First initialization exited, trying a second cold boot on this disposable copy",flush=True)
                    host("BOOT",dest)
        except subprocess.CalledProcessError:raise SystemExit(1)
        finally:
            for frame in dest.glob("*.rgba"):
                shutil.copyfile(frame,scratch/frame.name)
                raw=frame.read_bytes()
                if len(raw)==1280*720*4:
                    got_pixels=any(raw[0::4]) or any(raw[1::4]) or any(raw[2::4])
                print("Scanout:",frame.name,"nonblack" if got_pixels else "black or missing")
            for f in dest.glob("*.log"):
                report=scratch/f.name
                shutil.copyfile(f,report)
                print(report)
                print('\n'.join(l for l in report.read_text(errors='replace').splitlines() if not l.startswith('HiLogBase:'))[-3200:])
    if "--boot" in sys.argv and not got_pixels:
        print("No visible content; the desktop has not passed validation.")
        raise SystemExit(2)
if __name__=='__main__':main()
