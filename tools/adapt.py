"""Apply the Linux display patches to a clean, pinned upstream copy."""
import hashlib
from pathlib import Path
import subprocess, tempfile

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = {'link.h': '86956080d1666e99cffe6421ca74eac7a117ae7021b61cdc7f0bb6e1ae6b7521', 'display/composer.cc': 'f83cf88d08593c9f8c886c418cbd1e5da3ea0f629d4b01ba100d17fa453b8f7b', 'vulkan/icd.cc': 'aaeee130fc0b74eb713d2d3942a4ebdfb26fe4fb5d9eeb1643d84c2284f87a33',
            'display/gralloc.cc': 'ed1b3a922451706e6676dfd647ebc221d336cb4acf139918ca90913a05448678'}

def main():
    out=ROOT/"build/adapted"
    out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        for source,checksum in EXPECTED.items():
            name=Path(source).name
            original=ROOT/"upstream/Droidmony/drivers"/source
            patch=ROOT/"patches"/(name+".patch")
            item=Path(temp)/name
            item.write_bytes(original.read_bytes())
            subprocess.run(["git","apply","--whitespace=nowarn",str(patch)],cwd=temp,check=True)
            blob=item.read_bytes()
            if hashlib.sha256(blob).hexdigest()!=checksum:
                raise RuntimeError(f"{source}: patch output does not match the tested version")
            (out/name).write_bytes(blob)

if __name__=="__main__":main()
