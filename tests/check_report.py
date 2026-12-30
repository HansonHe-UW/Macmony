"""Verify the saved smoke records, without booting or modifying any VM."""
from pathlib import Path
import re
folder=Path(__file__).resolve().parents[1]/'docs/validation'
a=(folder/'smoke.txt').read_text()
b=(folder/'graphics.txt').read_text()
def require(condition,detail):
    if not condition:raise ValueError(detail)
boots=re.findall(r'^Boot (\d+) HR1 aarch64 4096 ipc-ok msh=42 \S+ in (\d+) ms$',a,re.M)
require([k for k,_ in boots]==list('0123'),'boot sequence')
require(re.findall(r'^Powered off (\d+)$',a,re.M)==list('0123'),'poweroff sequence')
writes=re.findall(r'^committed ([0-9a-f]{32})$',a,re.M)
reads=re.findall(r'^read VALUE (\w+)$',a,re.M)
require(len(set(writes))==3 and len(reads)==4 and writes==reads[1:],'disk persistence')
require('INTERRUPT: discarded lab VM after heartbeat' in a and 'DISPLAY OK 600' in a,'recovery')
marks=re.findall(r'^frames=(\d+) fd=(\d+)$',b,re.M)
require([int(x) for x,_ in marks]==list(range(100,601,100)),'missing display measurement')
require(len({n for _,n in marks})==1,'descriptors changed')
require('PASS display frames=600 pixels=137376000 overlay=200 delayed=1' in b,'graphics')
require(re.search(r'renderer: descriptors (\d+) -> \1\b',b),'renderer descriptors changed')
require('Power down' in b,'final stop')
print('OK: 4 cold boots, 3 persistence checks, 600 frames, 137376000 pixels, steady fd counts')
