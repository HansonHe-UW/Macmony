"""Short-lived warm boot baseline. Only operate on disposable APFS clones."""
from pathlib import Path
import os, subprocess, fcntl, argparse
from instance import BASE,ROOT
def run():
    os.umask(0o077)
    arg=argparse.ArgumentParser()
    arg.add_argument('folder',type=Path)
    source=arg.add_mutually_exclusive_group()
    source.add_argument('--prepare',action='store_true')
    source.add_argument('--cached',action='store_true')
    source.add_argument('--login',action='store_true',help='start from the copy taken after the setup guide')
    arg.add_argument('--label',required=True)
    opts=arg.parse_args()
    path=opts.folder.resolve()
    if path.parent!=Path('/private/tmp') or not path.name.startswith("hr-trial-"):raise ValueError('private test path required')
    if not opts.label.replace('-','').isalnum(): raise ValueError('alphanumeric label required')
    path.mkdir(exist_ok=True)
    if path.stat().st_uid!=os.getuid() or path.stat().st_mode&0o077:raise ValueError("owner-only trial folder required")
    if not (BASE/'matebook/verified.json').is_file():raise ValueError("No verified instance")
    with (BASE/'lab.lock').open('a+') as guard:
        fcntl.flock(guard,fcntl.LOCK_EX|fcntl.LOCK_NB)
        baseline=path/'base'
        dest=baseline if opts.prepare else path/opts.label
        src=BASE/'matebook' if opts.prepare else baseline
        if opts.cached or opts.login:
            src=BASE/('preview-seed-login' if opts.login else 'preview-seed-v3')
            if (src/'source.json').read_bytes()!=(BASE/'matebook/verified.json').read_bytes():
                raise ValueError('Preview cache does not match instance')
        dest.mkdir()
        subprocess.run(['/bin/cp','-c',src/'probe.img',dest/'probe.img'],check=True)
        os.chmod(dest/'probe.img',0o600)
        host=ROOT/'build/install-host'
        try:
            result=subprocess.run([host,'BOOT',dest],cwd=ROOT)
            print("guest host result",result.returncode,flush=True)
            result.check_returncode()
        finally:
            if not opts.prepare: (dest/'probe.img').unlink(missing_ok=True)
            for f in dest.glob('*.log'):
                for l in f.read_text(errors='ignore').splitlines():
                    if l.startswith(('FRAME ','VISIBLE FRAME','DISPLAY frame=','SESSION services stopped','fault:','Reason:Signal','HRERR','EXIT cause')) or 'All boot events are fired' in l:
                        print(l[:185])
if __name__=='__main__':run()
