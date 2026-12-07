"""Tests of bench/runner.py with fake solvers written here (no network, no work/, no build/)."""
import json
import os
import signal
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from bench import runner  # noqa: E402
from bench.certify import altered_model, output_format_error  # noqa: E402

CNF = "p cnf 3 3\n1 2 0\n-1 3 0\n-2 -3 0\n"

SAT_SOLVER = """#!{python}
import sys
with open({counter!r}, "a") as f:
    f.write(sys.argv[-1] + "\\n")
print("c fake")
print("s SATISFIABLE")
print("v 1 -2 3 0")
sys.exit(10)
"""

SLEEP_SOLVER = """#!{python}
import time
time.sleep(30)
"""

SEGV_SOLVER = """#!{python}
import os, signal
os.kill(os.getpid(), signal.SIGSEGV)
"""


class RunnerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.counter = os.path.join(self.dir, "calls.txt")
        self.instances = []
        for name in ("c.cnf", "a.cnf", "b.cnf"):
            self.instances.append(self.write(os.path.join("inst", name), CNF))

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel, text, mode=0o644):
        path = os.path.join(self.dir, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, mode)
        return path

    def solver(self, name, template):
        text = template.format(python=sys.executable, counter=self.counter)
        return self.write(name, text, 0o755)

    def config(self, binary, time_limit=60):
        spec = runner.SolverSpec("fake", binary, "stdout")
        return runner.RunConfig(run="t", solver=spec, time_limit=time_limit, verify_limit=60,
                                runs_root=os.path.join(self.dir, "runs"),
                                proofs_dir=os.path.join(self.dir, "proofs"))

    def calls(self):
        try:
            with open(self.counter) as f:
                return len(f.read().splitlines())
        except FileNotFoundError:
            return 0

    def test_sat_rows_header_and_order(self):
        cfg = self.config(self.solver("sat.py", SAT_SOLVER))
        rows = runner.run_set(cfg, self.instances, lambda name: "sat")
        self.assertEqual([r["instance"] for r in rows], ["a.cnf", "b.cnf", "c.cnf"])
        for r in rows:
            self.assertEqual(r["answer"], "SAT")
            self.assertEqual(r["exit_code"], "10")
            self.assertEqual(r["signal"], "0")
            self.assertEqual(r["time_limit_hit"], "0")
            self.assertEqual(r["model_ok"], "1")
            self.assertEqual(r["verifier"], "none")
            self.assertEqual(r["verify_result"], "NA")
        with open(os.path.join(cfg.run_dir, "runs.csv")) as f:
            lines = f.read().splitlines()
        self.assertEqual(lines[0], runner.HEADER)
        self.assertEqual(lines[0], "instance,solver,solver_sha256,expected,answer,exit_code,signal,"
                         "time_limit_hit,wall_s,cpu_s,maxrss_kib,proof_bytes,proof_sha256,verifier,"
                         "verify_result,verify_wall_s,verify_maxrss_kib,model_ok")
        self.assertEqual([ln.split(",")[0] for ln in lines[1:]], ["a.cnf", "b.cnf", "c.cnf"])
        for stem in ("a", "b", "c"):
            self.assertTrue(os.path.exists(os.path.join(cfg.run_dir, stem + ".out")))
            self.assertTrue(os.path.exists(os.path.join(cfg.run_dir, stem + ".err")))

    def test_sleeping_solver_is_killed_at_the_limit(self):
        cfg = self.config(self.solver("sleep.py", SLEEP_SOLVER), time_limit=1)
        [row] = runner.run_set(cfg, self.instances[:1], lambda name: "unknown")
        self.assertEqual(row["answer"], "NONE")
        self.assertEqual(row["time_limit_hit"], "1")
        self.assertEqual(row["signal"], str(int(signal.SIGTERM)))
        self.assertLess(float(row["wall_s"]), 1 + runner.KILL_GRACE_S)

    def test_crashing_solver_reports_its_signal(self):
        cfg = self.config(self.solver("segv.py", SEGV_SOLVER))
        [row] = runner.run_set(cfg, self.instances[:1], lambda name: "sat")
        self.assertEqual(row["answer"], "NONE")
        self.assertEqual(row["signal"], str(int(signal.SIGSEGV)))
        self.assertEqual(row["time_limit_hit"], "0")
        self.assertEqual(row["model_ok"], "NA")

    def test_rows_reused_when_meta_matches_and_redone_when_sha_changes(self):
        binary = self.solver("sat.py", SAT_SOLVER)
        runner.run_set(self.config(binary), self.instances, lambda name: "sat")
        self.assertEqual(self.calls(), 3)
        runner.run_set(self.config(binary), self.instances, lambda name: "sat")
        self.assertEqual(self.calls(), 3)
        with open(binary, "a") as f:
            f.write("# changed\n")
        cfg = self.config(binary)
        rows = runner.run_set(cfg, self.instances, lambda name: "sat")
        self.assertEqual(self.calls(), 6)
        with open(os.path.join(cfg.run_dir, "meta.json")) as f:
            meta = json.load(f)
        self.assertEqual(meta["solver_sha256"], runner.sha256_file(binary))
        self.assertTrue(all(r["solver_sha256"] == meta["solver_sha256"] for r in rows))

    def test_minisat_res_answer(self):
        res = self.write("x.res", "SAT\n1 -2 3 0\n")
        self.assertEqual(runner.parse_answer(res, "minisat"), "SAT")
        res = self.write("y.res", "INDET\n")
        self.assertEqual(runner.parse_answer(res, "minisat"), "UNKNOWN")


class ClassifyTest(unittest.TestCase):
    def test_drat_trim(self):
        c = runner.classify_drat_trim
        self.assertEqual(c("c parsing\n\rs VERIFIED\n"), "VERIFIED")
        self.assertEqual(c("c parsing\r\n\rs NOT VERIFIED\n"), "REJECTED")
        self.assertEqual(c("c progress\ns TIMEOUT\n"), "TIMEOUT")
        self.assertEqual(c("c parsing\nc MEMOUT\n"), "MEMOUT")
        self.assertEqual(c("c parsing\n"), "ERROR")
        self.assertEqual(c("c parsing\n", killed=True), "TIMEOUT")

    def test_cake_lpr(self):
        c = runner.classify_cake_lpr
        self.assertEqual(c("s VERIFIED UNSAT\n"), "VERIFIED")
        self.assertEqual(c("c Checking LRAT\ns VERIFIED UNSAT\n"), "VERIFIED")
        self.assertEqual(c("c clause index unavailable\n"), "REJECTED")
        self.assertEqual(c("s VERIFIED UNSATISFIABLE\n"), "REJECTED")
        self.assertEqual(c("", exit_code=0, sig=0, killed=True), "TIMEOUT")
        self.assertEqual(c("", exit_code=-9, sig=9), "ERROR")


class FormatTest(unittest.TestCase):
    def test_valid_and_invalid_outputs(self):
        ok = b"c x\ns SATISFIABLE\nv 1 -2\nv 3 0\n"
        self.assertIsNone(output_format_error(ok, 3, 10))
        self.assertIsNone(output_format_error(b"s UNSATISFIABLE\n", 3, 20))
        self.assertIsNotNone(output_format_error(ok, 3, 20))
        self.assertIsNotNone(output_format_error(b"s SATISFIABLE\nv 1 -2 0\n", 3, 10))
        self.assertIsNotNone(output_format_error(b"s SATISFIABLE\nv 1 -2 3\n", 3, 10))
        self.assertIsNotNone(output_format_error(b"hello\ns UNKNOWN\n", 3, 0))
        self.assertIsNotNone(output_format_error(b"s UNKNOWN\ns UNKNOWN\n", 3, 0))

    def test_altered_model_falsifies_a_clause(self):
        clauses = [[1, 2], [-1, 3], [-2, -3]]
        altered = altered_model(clauses, [1, -2, 3])
        true = set(altered)
        self.assertTrue(any(not any(l in true for l in c) for c in clauses))


if __name__ == "__main__":
    unittest.main()
