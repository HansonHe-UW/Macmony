"""Parse a complete scripted run. Times are guest monotonic microseconds."""
from pathlib import Path
import re
import sys

STEPS = "unlock open drag1 scroll1 pages1 drag2 scroll2 pages2 end".split()


def load(path):
    text = Path(path).read_text(errors="replace")
    # Serial writes from different processes can share a line. Require a
    # complete record at its end, then validate order and sequence numbers.
    marks = [(name, int(ts)) for name, ts in
             re.findall(r"WORK (\S+) (\d+)[ \t]*$", text, re.M)]
    if [name for name, _ in marks] != STEPS or any(
            a >= b for (_, a), (_, b) in zip(marks, marks[1:])):
        raise SystemExit("Missing or unordered WORK markers. Use a complete work-test log.")
    start, end = marks[0][1], marks[-1][1]
    frames = [(int(n), int(t)) for n, t in
              re.findall(r"PACE (\d+) (\d+) \d+ \d+ \d+[ \t]*$", text, re.M)
              if start <= int(t) < end]
    if len(frames) < 2:
        raise SystemExit("Missing PACE records. Enable HR_PROF=1.")
    if any(n >= m or a > b for (n, a), (m, b) in zip(frames, frames[1:])):
        raise SystemExit("Out-of-order frame records")
    missing = sum(m - n - 1 for (n, _), (m, _) in zip(frames, frames[1:]))
    if missing:
        print(f"Warning: missing {missing} submission records. Excluding incomplete intervals.",
              file=sys.stderr)
    return text, marks, frames


def intervals(frames, start, end):
    # Attribute each complete gap once, to the step where the next frame arrived.
    for (n, a), (m, b) in zip(frames, frames[1:]):
        if m == n + 1 and start <= b < end:
            yield a, b


def percentile(values, percent):
    if not values:
        return "-"
    ordered = sorted(values)
    rank = (len(ordered) * percent + 99) // 100
    return f"{ordered[rank - 1] / 1000:.1f}"
