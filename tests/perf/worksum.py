"""Guest submission intervals and CPU estimates per scripted step. Usage: worksum.py LOG ..."""
from collections import Counter
from pathlib import Path
import re
import sys
from timeline import load, intervals, percentile


def summary(path):
    text, marks, frames = load(path)
    prof = []
    for match in re.finditer(r"^PROF (\d+) rs=[\d.]+ dd=([\d.]+) top=(\S*) dtop=", text, re.M):
        threads = Counter()
        for item in filter(None, match[3].split(",")):
            name, _, value = item.rpartition(":")
            threads[re.sub(r"[-_:]?\d+$", "", name)] += float(value)
        prof.append((int(match[1]), float(match[2]), threads))

    print("==", Path(path).name)
    print("step     frames submit/s median_ms p95_ms max_ms >=50ms >=400ms gap_s | RSUni llvmp display cpu-s")
    for (name, a), (_, b) in zip(marks, marks[1:]):
        count = sum(a <= t < b for _, t in frames)
        gaps = [y - x for x, y in intervals(frames, a, b)]
        slow = [g for g in gaps if g >= 50_000]
        th = Counter()
        display = 0
        for ts, cpu, row in prof:
            if a < ts <= b:
                th.update(row)
                display += cpu
        print(f"{name:9s}{count:6d}{count * 1e6 / (b-a):9.1f}{percentile(gaps,50):>10s}"
              f"{percentile(gaps,95):>7s}{percentile(gaps,100):>8s}{len(slow):7d}"
              f"{sum(g >= 400_000 for g in gaps):8d}{sum(slow)/1e6:6.2f} |"
              f"{th['RSUniRenderThre']/1000:6.2f}{th['llvmpipe']/1000:6.2f}{display/1000:8.2f}")
    print("Gaps include idle time. Use execsum.py for 2 ms execution-thread samples.")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Usage: worksum.py LOG ...")
    for path in sys.argv[1:]:
        summary(path)
