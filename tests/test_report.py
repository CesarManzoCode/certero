"""Tests of bench/report.py (publish and report) on data written here (no network, no work/,
no build/)."""
import contextlib
import csv
import io
import json
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from bench import report, scoring  # noqa: E402
from bench.runner import COLUMNS, HEADER  # noqa: E402

SOLVERS = ("certero", "minisat", "glucose", "cadical", "kissat")
NAMES = scoring.MAIN_NAMES
SAT_NAMES = [n for n in NAMES if scoring.expected_of(n) == "sat"]
UNSAT_NAMES = [n for n in NAMES if scoring.expected_of(n) == "unsat"]

CONDITIONS = {"cpu_model": "Test CPU", "kernel": "1.0", "governor": "performance", "boost": "0",
              "compiler": "gcc 1", "network_interfaces": ["lo"],
              "isolation": "unshare --user --map-current-user --net",
              "memory_limit_bytes": 4294967296, "time_limit_s": 600, "verify_limit_s": 3000,
              "parallel_runs": 3, "started": "2026-01-01T00:00:00Z",
              "finished": "2026-01-02T00:00:00Z"}


def row(solver, instance, wall="1.000", **kw):
    """A row that solves `instance` with the answer of annex A."""
    sat = scoring.expected_of(instance) == "sat"
    r = dict.fromkeys(COLUMNS, "")
    r.update(instance=instance, solver=solver, solver_sha256=solver[0] * 64,
             expected=scoring.expected_of(instance), answer="SAT" if sat else "UNSAT",
             exit_code="10" if sat else "20", signal="0", time_limit_hit="0", wall_s=wall,
             cpu_s=wall, maxrss_kib="1000", verifier="none", verify_result="NA",
             model_ok="1" if sat else "NA")
    if solver == "certero":
        r.update(proof_bytes="10", proof_sha256="c" * 64)
        if not sat:
            r.update(verifier="drat-trim", verify_result="VERIFIED", verify_wall_s="2.000",
                     verify_maxrss_kib="2000")
    r.update(kw)
    return r


def synthetic_rows():
    """{solver: [rows]} over the 60 instances of annex A. Every answer is right and takes 1 s
    unless changed below."""
    rows = {s: {n: row(s, n) for n in NAMES} for s in SOLVERS}
    # certero: one UNSAT whose verification ran out (not solved) and one UNKNOWN at the limit.
    rows["certero"][UNSAT_NAMES[0]].update(verify_result="TIMEOUT", verify_wall_s="3000.000")
    rows["certero"][SAT_NAMES[0]].update(answer="UNKNOWN", exit_code="0", wall_s="600.100",
                                         model_ok="NA", proof_bytes="99")
    # minisat: everything solved in 2.5 s.
    for n in NAMES:
        rows["minisat"][n].update(wall_s="2.500")
    # glucose: a model the checker rejects.
    rows["glucose"][SAT_NAMES[0]].update(model_ok="0")
    # cadical: everything in 0.5 s, but an UNSAT on a sat instance (contradicts GBD).
    for n in NAMES:
        rows["cadical"][n].update(wall_s="0.500")
    rows["cadical"][SAT_NAMES[1]].update(answer="UNSAT", exit_code="20", model_ok="NA")
    # kissat: a solve just under the limit and one killed by it.
    rows["kissat"][UNSAT_NAMES[1]].update(wall_s="599.999")
    rows["kissat"][UNSAT_NAMES[2]].update(answer="NONE", exit_code="0", signal="15",
                                          time_limit_hit="1", wall_s="600.010")
    return {s: [rows[s][n] for n in NAMES] for s in SOLVERS}


# Written by hand from synthetic_rows():
# certero: 29 SAT + 29 UNSAT in 1 s, two unsolved -> 58 + 2 * 1200 = 2458.0
# minisat: 60 in 2.5 s -> 150.0
# glucose: 59 in 1 s, one bad model -> 59 + 1200 = 1259.0
# cadical: 59 in 0.5 s, one contrary to GBD -> 29.5 + 1200 = 1229.5
# kissat: 58 in 1 s, 599.999 s, one killed -> 58 + 599.999 + 1200 = 1857.999 -> 1858.0
EXPECTED_TABLE = """| solver | sat | unsat | solved | par2 |
| --- | --- | --- | --- | --- |
| certero | 29 | 29 | 58 | 2458.0 |
| minisat | 30 | 30 | 60 | 150.0 |
| glucose | 29 | 30 | 59 | 1259.0 |
| cadical | 29 | 30 | 59 | 1229.5 |
| kissat | 30 | 29 | 59 | 1858.0 |
"""


def csv_text(rows):
    buf = io.StringIO()
    buf.write(HEADER + "\n")
    w = csv.writer(buf, lineterminator="\n")
    for r in rows:
        w.writerow([r[c] for c in COLUMNS])
    return buf.getvalue()


def run(func, argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = func(argv)
    return code, out.getvalue().splitlines()[-1]


class PublishTest(unittest.TestCase):
    def make_runs(self, d):
        runs = os.path.join(d, "runs")
        data = synthetic_rows()
        for s in SOLVERS:
            os.makedirs(os.path.join(runs, s))
            # Written in reverse order: publish sorts by instance.
            with open(os.path.join(runs, s, "runs.csv"), "w") as f:
                f.write(csv_text(reversed(data[s])))
        with open(os.path.join(runs, "conditions.json"), "w") as f:
            json.dump(CONDITIONS, f, indent=2, sort_keys=True)
            f.write("\n")
        return runs

    def test_order_and_bytes(self):
        with tempfile.TemporaryDirectory() as d:
            runs = self.make_runs(d)
            results = os.path.join(d, "results")
            code, last = run(report.cmd_publish, ["--runs", runs, "--results", results])
            self.assertEqual((code, last), (0, "PASA publicacion"))
            with open(os.path.join(results, "main2025.csv"), "rb") as f:
                lines = f.read().splitlines(keepends=True)
            self.assertEqual(lines[0], (HEADER + "\n").encode())
            self.assertEqual(len(lines), 1 + 5 * 60)
            body = lines[1:]
            keys = [(line.split(b",")[1].decode(), line.split(b",")[0].decode()) for line in body]
            self.assertEqual(keys, [(s, n) for s in SOLVERS for n in NAMES])
            # Every published row is a line of its runs.csv, byte for byte.
            for s in SOLVERS:
                with open(os.path.join(runs, s, "runs.csv"), "rb") as f:
                    raw = f.read().splitlines(keepends=True)[1:]
                self.assertEqual(sorted(raw), [line for line in body
                                               if line.split(b",")[1] == s.encode()])
            for name in ("conditions.json",):
                with open(os.path.join(runs, name), "rb") as a, \
                        open(os.path.join(results, name), "rb") as b:
                    self.assertEqual(a.read(), b.read())

    def test_bad_header_fails(self):
        with tempfile.TemporaryDirectory() as d:
            runs = self.make_runs(d)
            with open(os.path.join(runs, "glucose", "runs.csv"), "w") as f:
                f.write("instance,solver\n")
            code, last = run(report.cmd_publish,
                             ["--runs", runs, "--results", os.path.join(d, "results")])
            self.assertEqual((code, last), (1, "FALLA publicacion"))

    def test_missing_solver_fails(self):
        with tempfile.TemporaryDirectory() as d:
            runs = self.make_runs(d)
            os.remove(os.path.join(runs, "kissat", "runs.csv"))
            code, last = run(report.cmd_publish,
                             ["--runs", runs, "--results", os.path.join(d, "results")])
            self.assertEqual((code, last), (1, "FALLA publicacion"))


class ReportTest(unittest.TestCase):
    def make_results(self, d):
        data = synthetic_rows()
        with open(os.path.join(d, "main2025.csv"), "w") as f:
            f.write(csv_text([r for s in SOLVERS for r in data[s]]))
        with open(os.path.join(d, "conditions.json"), "w") as f:
            json.dump(CONDITIONS, f)
        return os.path.join(d, "REPORT.md")

    def read(self, path):
        with open(path, "rb") as f:
            return f.read()

    def test_table(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.make_results(d)
            code, last = run(report.cmd_report, ["--results", d])
            self.assertEqual((code, last), (0, "PASA informe"))
            text = self.read(path).decode()
            self.assertIn(EXPECTED_TABLE, text)
            # The allowed conclusion comes before the numbers.
            self.assertLess(text.index("**comparable**"), text.index(report.TABLE_HEADER))
            for value in ("Test CPU", "performance", "2026-01-02T00:00:00Z"):
                self.assertIn(value, text)
            # Per instance: the certero UNSAT whose verification ran out does not count.
            line = next(x for x in text.splitlines() if x.startswith("| " + UNSAT_NAMES[0]))
            self.assertIn("UNSAT 1.000 (no cuenta) | 10 | 3000.000 | 2000 |", line)

    def test_deterministic(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.make_results(d)
            run(report.cmd_report, ["--results", d])
            first = self.read(path)
            run(report.cmd_report, ["--results", d])
            self.assertEqual(first, self.read(path))

    def test_hand_edit_fails(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.make_results(d)
            run(report.cmd_report, ["--results", d])
            self.assertEqual(run(report.cmd_report, ["--results", d, "--check"]),
                             (0, "PASA informe"))
            for old, new in (("| certero | 29 | 29 | 58 | 2458.0 |",
                              "| certero | 29 | 29 | 58 | 2458.1 |"),
                             ("| kissat | 30 | 29 | 59 | 1858.0 |",
                              "| kissat | 30 | 30 | 59 | 1858.0 |")):
                run(report.cmd_report, ["--results", d])
                text = self.read(path).decode()
                self.assertIn(old, text)
                with open(path, "w") as f:
                    f.write(text.replace(old, new))
                self.assertEqual(run(report.cmd_report, ["--results", d, "--check"]),
                                 (1, "FALLA informe"), new)

    def test_recount_is_exact(self):
        with tempfile.TemporaryDirectory() as d:
            self.make_results(d)
            counts = report.recount(os.path.join(d, "main2025.csv"))
        self.assertEqual(counts["kissat"], (30, 29, 59, 1857999))
        self.assertEqual(counts["cadical"], (29, 30, 59, 1229500))


if __name__ == "__main__":
    unittest.main()
