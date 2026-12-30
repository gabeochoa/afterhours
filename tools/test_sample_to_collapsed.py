#!/usr/bin/env python3
import io
import tempfile
import unittest
from collections import Counter
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

import sample_to_collapsed as s2c


class SampleToCollapsedTests(unittest.TestCase):
    def parse(self, sample_text: str) -> Counter:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "sample.txt"
            p.write_text(sample_text, encoding="utf-8")
            out = Counter()
            s2c.parse_file(p, out)
            return out

    def test_parse_file_collapses_simple_stack(self) -> None:
        out = self.parse("""Call graph:
    10 Thread_1   DispatchQueue_1: com.apple.main-thread  (serial)
      10 main (in app) + 100  [0x1]
        10 update (in app) + 50  [0x2]
          10 render (in app) + 25  [0x3]
""")
        # Root first, leaf last, weighted by the samples that stopped there.
        self.assertEqual(
            out, Counter({"main (in app);update (in app);render (in app)": 10}))

    def test_siblings_and_self_samples(self) -> None:
        out = self.parse("""Call graph:
    10 Thread_1
      10 main (in app) + 1  [0x1]
        6 update (in app) + 1  [0x2]
        3 render (in app) + 1  [0x3]
    4 Thread_2
      4 worker (in app) + 1  [0x4]

Total number in stack (recursive counted multiple, when >=5):
        10 main (in app) + 1  [0x1]
""")
        # render is update's sibling, not its child; main keeps the one
        # sample that entered neither; the second thread starts a new
        # stack, and the summary after the graph adds nothing.
        self.assertEqual(out, Counter({
            "main (in app)": 1,
            "main (in app);update (in app)": 6,
            "main (in app);render (in app)": 3,
            "worker (in app)": 4,
        }))

    def test_graph_markers_offset_lists_and_unknown_frames(self) -> None:
        # A real capture, by shape: sample draws + | : ! through the depth
        # column wherever a sibling follows, lists offsets for a frame seen
        # at several instructions, and gives ??? no offset at all. By hand,
        # main keeps 100-60-35=5, update 60-25-30=5, render 35-20-10=5.
        out = self.parse("""Call graph:
    100 Thread_1   DispatchQueue_1: com.apple.main-thread  (serial)
    + 100 main (in app) + 40  [0x1]
    + ! 60 update (in app) + 12  [0x2]
    + ! : 25 physics (in app) + 48,56,...  [0x3,0x4,...]
    + ! : 30 anim (in app) + 8  [0x5]
    +   35 render (in app) + 4  [0x6]
    +     20 draw (in app) + 0,4  [0x7,0x8]
    +     10 ???  (in <unknown binary>)  [0x9]
    7 Thread_2
      7 worker (in app) + 1  [0xa]

Total number in stack (recursive counted multiple, when >=5):
        100 main (in app) + 40  [0x1]
""")
        self.assertEqual(out, Counter({
            "main (in app)": 5,
            "main (in app);update (in app)": 5,
            "main (in app);update (in app);physics (in app)": 25,
            "main (in app);update (in app);anim (in app)": 30,
            "main (in app);render (in app)": 5,
            "main (in app);render (in app);draw (in app)": 20,
            "main (in app);render (in app);???  (in <unknown binary>)": 10,
            "worker (in app)": 7,
        }))
        self.assertEqual(sum(out.values()), 107)

    def test_absolute_path_and_missing_file(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "sample.txt"
            p.write_text(
                "Call graph:\n    5 main (in app) + 1  [0x1]\n",
                encoding="utf-8")
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                self.assertEqual(s2c.main(["s2c", str(p)]), 0)
            self.assertIn("main (in app) 5", stdout.getvalue())

            with redirect_stderr(io.StringIO()):
                self.assertNotEqual(
                    s2c.main(["s2c", str(Path(td) / "missing.txt")]), 0)


if __name__ == "__main__":
    unittest.main()
