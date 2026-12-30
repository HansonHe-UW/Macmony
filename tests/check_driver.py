"""Require an actual device and a completed readback on each independent path."""
from pathlib import Path
import sys,re
p=Path(sys.argv[1]) if len(sys.argv)>1 else Path(__file__).resolve().parents[1]/'docs/validation/driver.txt'
s=p.read_text()
for mode in ['direct','system']:
    run=re.search(r'(?ms)^BEGIN [^\n]+ '+mode+r'\n(.+?)^END result=(-?\d+)',s)
    if run is None or run.group(2)!='0':raise SystemExit('driver failed: '+mode)
    for item in ['ELF main reached','VK_OHOS_native_buffer=1','VK_OHOS_external_memory=1','PASS 4096 RGBA8 pixels']:
        if item not in run.group(1):raise SystemExit(f'{mode}: missing {item}')
if 'Power down' not in s:raise SystemExit('missing clean shutdown')
print('OK: system loader and direct ICD each verified 4096 pixels')
