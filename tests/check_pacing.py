"""Summarize a diagnostic run. All timings are guest submissions, never screen FPS."""
from pathlib import Path
from statistics import median
from math import ceil
import argparse
import re

def batch_summary(text):
    """Use cumulative snapshots, never sum the repeated serial log tails."""
    if re.search(r"fallback=original|BATCH (?:check=.* over2=|IO .* failed=)[1-9]",text):
        raise ValueError("batch fallback or pixel mismatch")
    count=0
    result=""
    for line in text.splitlines():
        match=re.search(r"render_service BATCH IO packets=(\d+) steps=(\d+) failed=0 ",line)
        if match:
            packets,steps=map(int,match.groups())
            if not 6*packets<=steps<=7*packets:
                raise ValueError("inconsistent batch step count")
            if packets>count:
                count=packets
                result=line[match.start():]
    if not count or not re.search(r"render_service BATCH CACHE texture=[1-9]",text):
        raise ValueError("no batch or texture reuse evidence")
    if "FLOW mode=4 " in text and "render_service BATCH Apple batches=" not in text:
        raise ValueError("no Metal batch used")
    return result

def summarize(frames):
    if len(frames)<2:
        return "insufficient"
    intervals=[b[1]-a[1] for a,b in zip(frames,frames[1:])]
    replies=[row[2] for row in frames]
    def p95(items):
        return sorted(items)[ceil(.95*len(items))-1]
    return (f"frames={len(frames)} spanMs={sum(intervals)/1000:.1f} "
            f"medianUs={median(intervals):.0f} p95Us={p95(intervals)} maxUs={max(intervals)} "
            f"over50ms={sum(g>50000 for g in intervals)} "
            f"ackMedianUs={median(replies):.0f} ackP95Us={p95(replies)}")

def report(path):
    s=path.read_text(errors="replace")
    if not all(x in s for x in ("network_devices=0 eth0=0","SESSION boot complete",
                               "different=0","samples=1440","Power down")):
        raise ValueError(f"incomplete or non-isolated run: {path}")
    if any(x in s for x in ("METAL fallback","fault:","renderer stopped")):
        raise ValueError(f"invalid run: {path}")
    frames=[tuple(map(int,row)) for row in re.findall(r"PACE (\d+) (\d+) (\d+) (\d+) (\d+)",s)]
    if not frames or any(f[0]!=i+1 for i,f in enumerate(frames)):
        raise ValueError(f"missing frame records: {path}")
    print(path.parent.name)
    # Fixed frame-number window, not guaranteed to be identical content.
    print("transition",summarize([f for f in frames if 265<=f[0]<=340]))
    for tag in ("MOTION","HUD"):
        start=re.search(tag+r" start=(\d+)",s)
        if not start:
            if tag=="HUD":continue
            raise ValueError(f"missing {tag} start")
        end=re.search(tag+r" end=(\d+) samples=(\d+)",s)
        if not end or int(end[2])!=(1440 if tag=="MOTION" else 120) or int(end[1])-int(start[1])<11000000:
            raise ValueError(f"incomplete {tag} cycle")
        print(tag.lower(),summarize([f for f in frames if 1000000<=f[1]-int(start[1])<11000000]))
    counts=re.findall(r"FLOW mode=.*",s)
    if counts:print(counts[-1])
    if re.search(r"FLOW mode=[45] ",s):print(batch_summary(s))
    # A repeated tail can contain the preceding snapshot as well.
    ranked=re.findall(r"render_service (PROFILE at=(\d+) .*?)\r?\n",s)
    if ranked:
        latest=max(int(at) for _,at in ranked)
        for line in dict.fromkeys(line for line,at in ranked if int(at)==latest):
            print(line)

if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("logs",type=Path,nargs="+")
    for item in parser.parse_args().logs: report(item)
