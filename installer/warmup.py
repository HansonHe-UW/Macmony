"""Prepare a private, unattended base for subsequent disposable previews."""
import fcntl, os, shutil, subprocess, tempfile
from pathlib import Path
from instance import BASE, host
from validation import check

def main():
    os.umask(0o077)
    source=BASE/'matebook'
    cache=BASE/'preview-seed-v3'
    if not (source/'verified.json').is_file():raise ValueError("Missing verified instance")
    with (BASE/'lab.lock').open('a+') as guard:
        fcntl.flock(guard,fcntl.LOCK_EX|fcntl.LOCK_NB)
        if cache.exists():raise FileExistsError(cache)
        probes=BASE/'probes'
        probes.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='warmup-',dir=BASE) as tmp:
            data=Path(tmp)
            stage=data/'seed'
            stage.mkdir()
            subprocess.run(['/bin/cp','-c',source/'probe.img',stage/'probe.img'],check=True)
            log=None
            try:
                # No VM view or host input. Only create a seed from a fresh copy.
                host('BOOT',stage)
            finally:
                for f in stage.glob('boot-*'):
                    if f.suffix=='.log':log=probes/f.name
                    if f.suffix in {'.log','.rgba'}:f.rename(probes/f.name)
            if not log:raise ValueError('Missing fresh boot log')
            check(log)
            if any(line.startswith('INPUT ') for line in log.read_text(errors='replace').splitlines()):
                raise ValueError('Unexpected test input')
            shutil.copyfile(source/'verified.json',stage/'source.json')
            os.chmod(stage/'probe.img',0o400)
            stage.rename(cache)
            print("Prepared preview cache",cache)
if __name__=='__main__':main()
