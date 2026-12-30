"""Run with python3 -B tests/perf/test_reports.py, no guest or personal data required."""
from pathlib import Path
import subprocess
import sys
import unittest
from tempfile import TemporaryDirectory

from timeline import STEPS, intervals, load, percentile


class ReportTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.log = Path(temp.name) / "sample.log"
        self.data = [f"WORK {name} {i * 1000000}" for i, name in enumerate(STEPS)]
        self.data += [f"PACE {i} {v} 0 1 0" for i, v in enumerate(
            [10, 50010, 450010, 1050010, 7900000], 1)]
        self.data += ["PROF 20000 rs=10.0 dd=0.0 top=llvmpipe:5.0 dtop=",
                      "PCR 20001 2 libLLVM.so+1 runtime+3 0",
                      "VKU 2000000 1 render_service vkCmdDraw:2",
                      "VKU 2000000 2 unrelated vkCmdDraw:99",
                      "VKS 1400000 1 render_service hash=abc bytes=40",
                      "VKP 1500000 1 render_service id=1 vs=abc fs=def",
                      "VKD 2000000 1 render_service 1:2:0:12"]
        self.save()

    def save(self):
        self.log.write_text("\n".join(self.data) + "\n")

    def report(self, script):
        return subprocess.check_output([sys.executable, "-B", str(Path(__file__).with_name(script)),
                                        str(self.log)], text=True)

    def test_gaps(self):
        _, marks, frames = load(self.log)
        by_step = [[y-x for x, y in intervals(frames, a, b)]
                   for (_, a), (_, b) in zip(marks, marks[1:])]
        self.assertEqual(by_step[:2], [[50000, 400000], [600000]])
        self.assertEqual(sum(map(len, by_step)), 4)
        self.assertEqual(percentile(by_step[0], 95), "400.0")
        self.assertEqual(percentile([], 50), "-")
        self.assertIn(">=400ms", self.report("worksum.py"))
        self.assertIn("scroll1", self.report("gapsum.py"))
        self.assertIn("sampled ms", self.report("execsum.py"))
        self.assertIn("frames 5  calls 2", self.report("usagesum.py"))

    def test_missing_record(self):
        self.data.remove("PACE 2 50010 0 1 0")
        self.save()
        _, _, frames = load(self.log)
        self.assertEqual(list(intervals(frames, 0, 1000000)), [])

    def test_serial_interleaving(self):
        self.data[0] = "PCR 1 42 lib+1 runtime+2 0" + self.data[0]
        self.data[len(STEPS)+1] = "PROC top=display:24.0" + self.data[len(STEPS)+1]
        self.save()
        _, marks, frames = load(self.log)
        self.assertEqual(len(marks), len(STEPS))
        self.assertEqual(frames[1], (2, 50010))

    def test_incomplete_run(self):
        self.data.pop(1)
        self.save()
        with self.assertRaisesRegex(SystemExit, "WORK"):
            load(self.log)


if __name__ == "__main__":
    unittest.main()
