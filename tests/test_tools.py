"""Tests of tools/modelcheck.py, tools/randcnf.py and the offline parts of bench/ (no network, no work/)."""
import hashlib
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from bench import pins  # noqa: E402
from bench.fetch import cut_percent  # noqa: E402
from bench.gbd import gbd_hash  # noqa: E402

MODELCHECK = os.path.join(ROOT, "tools", "modelcheck.py")
RANDCNF = os.path.join(ROOT, "tools", "randcnf.py")

CNF = "c small formula\np cnf 3 3\n1 2 0\n-1 3 0\n-2 -3 0\n"


class TempDirTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text):
        path = os.path.join(self.tmp.name, name)
        with open(path, "w") as f:
            f.write(text)
        return path


class ModelCheckTest(TempDirTest):
    def check(self, output):
        cnf = self.write("f.cnf", CNF)
        out = self.write("f.out", output)
        p = subprocess.run([sys.executable, MODELCHECK, cnf, out], capture_output=True, text=True)
        return p.returncode, p.stdout.strip()

    def test_accepts_correct_model(self):
        self.assertEqual(self.check("s SATISFIABLE\nv 1 -2\nv 3 0\n"), (0, "MODEL OK"))

    def test_rejects_falsified_clause(self):
        rc, out = self.check("s SATISFIABLE\nv 1 2 3 0\n")
        self.assertEqual(rc, 1)
        self.assertTrue(out.startswith("MODEL BAD "), out)

    def test_rejects_contradictory_literals(self):
        rc, out = self.check("s SATISFIABLE\nv 1 -1 -2 3 0\n")
        self.assertEqual(rc, 1)
        self.assertTrue(out.startswith("MODEL BAD "), out)

    def test_rejects_missing_v_line(self):
        rc, out = self.check("s SATISFIABLE\n")
        self.assertEqual(rc, 1)
        self.assertTrue(out.startswith("MODEL BAD "), out)


class RandCnfTest(TempDirTest):
    def test_annex_d_control_example(self):
        out = os.path.join(self.tmp.name, "r340-1.cnf")
        subprocess.run([sys.executable, RANDCNF, "340", "3", "1", out], check=True)
        with open(out, "rb") as f:
            data = f.read()
        lines = data.split(b"\n")
        self.assertEqual(lines[:3], [b"p cnf 340 1448", b"-266 -120 171 0", b"26 -194 241 0"])
        self.assertTrue(data.endswith(b" 0\n"))
        self.assertEqual(len(lines), 1 + 1448 + 1)


class GbdHashTest(TempDirTest):
    STREAM = b"1 -2 0 2 3 -1 0 -3 0"

    def test_matches_hand_built_stream(self):
        path = self.write("a.cnf", "p cnf 3 3\n1 -2 0\n2 3 -1 0\n-3 0\n")
        self.assertEqual(gbd_hash(path), hashlib.md5(self.STREAM).hexdigest())

    def test_ignores_comments_spacing_and_header(self):
        path = self.write("b.cnf", "c comment\np cnf 9 99\n  1   -2 0 2\n3\t-1 0\nc another\n-3 0\n\n")
        self.assertEqual(gbd_hash(path), hashlib.md5(self.STREAM).hexdigest())


class CutPercentTest(unittest.TestCase):
    def test_cut_before_first_percent_line(self):
        text = b"c x\np cnf 2 1\n1 -2 0\n%\n0\n\n"
        self.assertEqual(cut_percent(text), b"c x\np cnf 2 1\n1 -2 0\n")

    def test_without_percent_unchanged(self):
        text = b"p cnf 1 1\n1 0\n"
        self.assertEqual(cut_percent(text), text)


class PinsTest(unittest.TestCase):
    def test_counts(self):
        self.assertEqual(len(pins.SATLIB_TARBALLS), 19)
        self.assertEqual(len(pins.MAIN_INSTANCES), 60)
        results = [r for _h, r, _f, _b in pins.MAIN_INSTANCES]
        self.assertEqual((results.count("sat"), results.count("unsat")), (30, 30))
        self.assertEqual(len(pins.DIMACS_EXPECTED), 240)
        self.assertEqual(len(pins.NEW_INSTANCES), 20)

    def test_refs_and_checkers(self):
        self.assertEqual(sorted(pins.REFS), ["cadical", "glucose", "kissat", "minisat"])
        self.assertEqual(sorted(pins.CHECKERS), ["cake_lpr", "drat-trim"])


if __name__ == "__main__":
    unittest.main()
