"""Tests of bench/scoring.py and bench/mainrun.py on data written here (no network, no unshare,
no work/, no build/)."""
import csv
import io
import json
import os
import signal
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from bench import mainrun, scoring  # noqa: E402
from bench.runner import COLUMNS, HEADER, read_rows, write_rows  # noqa: E402

SAT_H = "081f111af59344b61346367a930e24f6"     # sat in annex A
UNSAT_H = "0205e2dffaef93a90c239df31755f2e1"   # unsat in annex A
SAT_I, UNSAT_I = SAT_H + ".cnf", UNSAT_H + ".cnf"


def row(solver="certero", instance=SAT_I, **kw):
    r = dict.fromkeys(COLUMNS, "")
    r.update(instance=instance, solver=solver, expected=scoring.expected_of(instance),
             answer="UNKNOWN", exit_code="0", signal="0", time_limit_hit="0", wall_s="1.000",
             cpu_s="1.000", maxrss_kib="1000", verifier="none", verify_result="NA",
             model_ok="NA")
    if solver == "certero":
        r.update(proof_bytes="10", proof_sha256="a" * 64)
    r.update(kw)
    return r


def certero_unsat(instance=UNSAT_I, result="VERIFIED", **kw):
    fields = dict(answer="UNSAT", exit_code="20", verifier="drat-trim", verify_result=result,
                  verify_wall_s="2.000", verify_maxrss_kib="2000")
    fields.update(kw)
    return row("certero", instance, **fields)


def combined_csv(rows):
    buf = io.StringIO()
    buf.write(HEADER + "\n")
    w = csv.writer(buf, lineterminator="\n")
    for r in rows:
        w.writerow([r[c] for c in COLUMNS])
    return buf.getvalue()


class SolvedTest(unittest.TestCase):
    def test_annex_a(self):
        self.assertEqual(len(scoring.MAIN_NAMES), 60)
        self.assertEqual(scoring.expected_of(SAT_I), "sat")
        self.assertEqual(scoring.expected_of(UNSAT_I), "unsat")
        self.assertEqual(scoring.expected_of("other.cnf"), "unknown")
        self.assertEqual(scoring.MAIN_LIMIT_S, 600)

    def test_certero_sat_needs_good_model(self):
        self.assertTrue(scoring.is_solved(row(answer="SAT", model_ok="1")))
        self.assertFalse(scoring.is_solved(row(answer="SAT", model_ok="0")))

    def test_certero_unsat_needs_verified(self):
        self.assertTrue(scoring.is_solved(certero_unsat()))
        for result in ("TIMEOUT", "MEMOUT", "ERROR", "REJECTED"):
            self.assertFalse(scoring.is_solved(certero_unsat(result=result)), result)

    def test_unknown_is_not_solved(self):
        self.assertFalse(scoring.is_solved(row()))
        self.assertFalse(scoring.is_solved(row("kissat", answer="NONE")))

    def test_reference_wrong_model(self):
        self.assertTrue(scoring.is_solved(row("minisat", answer="SAT", model_ok="1")))
        self.assertFalse(scoring.is_solved(row("minisat", answer="SAT", model_ok="0")))

    def test_reference_contradicting_gbd(self):
        self.assertTrue(scoring.is_solved(row("kissat", UNSAT_I, answer="UNSAT")))
        self.assertFalse(scoring.is_solved(row("kissat", SAT_I, answer="UNSAT")))
        self.assertFalse(scoring.is_solved(row("glucose", UNSAT_I, answer="SAT", model_ok="1")))

    def test_time_at_the_limit(self):
        self.assertTrue(scoring.is_solved(row("cadical", answer="SAT", model_ok="1",
                                              wall_s="600.000")))
        self.assertFalse(scoring.is_solved(row("cadical", answer="SAT", model_ok="1",
                                               wall_s="600.001")))
        self.assertFalse(scoring.is_solved(row("cadical", answer="SAT", model_ok="1",
                                               wall_s="599.000", time_limit_hit="1",
                                               signal=str(int(signal.SIGTERM)))))
        self.assertFalse(scoring.is_solved(certero_unsat(signal=str(int(signal.SIGSEGV)))))

    def test_par2(self):
        rows = {SAT_I: row(answer="SAT", model_ok="1", wall_s="10.500"),
                UNSAT_I: certero_unsat(result="TIMEOUT", wall_s="3.000")}
        # One solved instance (10.5 s); the other 59, including the unverified UNSAT, cost 1200 s.
        self.assertAlmostEqual(scoring.par2(rows), 10.5 + 59 * 1200.0)
        self.assertAlmostEqual(scoring.par2({}), 60 * 1200.0)
        self.assertEqual(scoring.solved_count(rows), 1)

    def test_read_combined_csv(self):
        rows = [row(answer="SAT", model_ok="1"), row("minisat", answer="SAT", model_ok="1")]
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "main2025.csv")
            with open(path, "w", newline="") as f:
                f.write(combined_csv(rows))
            by_solver = scoring.read_combined_csv(path)
            self.assertEqual(set(by_solver), {"certero", "minisat"})
            self.assertEqual(by_solver["minisat"][SAT_I]["model_ok"], "1")
            with open(path, "w") as f:
                f.write("instance,solver\n")
            with self.assertRaises(ValueError):
                scoring.read_combined_csv(path)


class MainCorrectTest(unittest.TestCase):
    def test_counts(self):
        by_solver = {
            "certero": {SAT_I: row(answer="SAT", model_ok="1"),
                        UNSAT_I: row(instance=UNSAT_I, answer="SAT", model_ok="1")},
            "minisat": {SAT_I: row("minisat", answer="SAT", model_ok="1"),
                        UNSAT_I: row("minisat", UNSAT_I, answer="UNSAT")},
            "kissat": {SAT_I: row("kissat", answer="UNKNOWN")},
        }
        bad = mainrun.main_incorrect(by_solver)
        self.assertEqual([i for i, _ in bad], [UNSAT_I])
        self.assertIn("GBD unsat", bad[0][1])
        self.assertIn("minisat UNSAT", bad[0][1])

    def test_reference_disagreement_alone(self):
        h = "0876c518e5653369e20fb1ee0bb8db40.cnf"   # sat
        by_solver = {"certero": {h: row(instance=h, answer="SAT", model_ok="1")},
                     "cadical": {h: row("cadical", h, answer="UNSAT")}}
        self.assertEqual(len(mainrun.main_incorrect(by_solver)), 1)

    def test_unknown_is_never_incorrect(self):
        by_solver = {"certero": {SAT_I: row(answer="UNKNOWN")},
                     "minisat": {SAT_I: row("minisat", answer="SAT", model_ok="1")}}
        self.assertEqual(mainrun.main_incorrect(by_solver), [])


class MainCertTest(unittest.TestCase):
    def test_timeout_is_unsolved_not_failure(self):
        rows = {SAT_I: row(answer="SAT", model_ok="1"),
                UNSAT_I: certero_unsat(result="TIMEOUT")}
        self.assertEqual(mainrun.main_cert(rows), (1, []))

    def test_rejected_and_bad_model_fail(self):
        rows = {SAT_I: row(answer="SAT", model_ok="0"),
                UNSAT_I: certero_unsat(result="REJECTED")}
        n, problems = mainrun.main_cert(rows)
        self.assertEqual(n, 0)
        self.assertEqual(len(problems), 2)


class CrashesTest(unittest.TestCase):
    def test_signals(self):
        term, kill, segv = (str(int(s)) for s in (signal.SIGTERM, signal.SIGKILL, signal.SIGSEGV))
        rows = {
            "a.cnf": row(instance="a.cnf"),
            "b.cnf": row(instance="b.cnf", signal=term, time_limit_hit="1"),
            "c.cnf": row(instance="c.cnf", signal=kill, time_limit_hit="1"),
            "d.cnf": row(instance="d.cnf", signal=segv, time_limit_hit="1"),
            "e.cnf": row(instance="e.cnf", signal=kill, time_limit_hit="0"),
            "f.cnf": row(instance="f.cnf", signal=""),
        }
        crashes = mainrun.count_crashes({"uf20": rows})
        self.assertEqual([i for _r, i, _s in crashes], ["d.cnf", "e.cnf", "f.cnf"])

    def test_from_csv_file(self):
        segv = str(int(signal.SIGSEGV))
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "runs.csv")
            write_rows(path, {"x.cnf": row(instance="x.cnf", signal=segv),
                              "y.cnf": row(instance="y.cnf")})
            crashes = mainrun.count_crashes({"dimacs": read_rows(path)})
        self.assertEqual(crashes, [("dimacs", "x.cnf", segv)])


class MemoryTest(unittest.TestCase):
    def test_declared_limit(self):
        self.assertTrue(mainrun.declared_memory_ok())
        self.assertFalse(mainrun.declared_memory_ok(5 << 30, 3))

    def test_peaks(self):
        lim = mainrun.MEMORY_LIMIT_KIB
        self.assertEqual(lim, 4 * 1024 * 1024)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "main2025.csv")
            with open(path, "w", newline="") as f:
                f.write(combined_csv([
                    row(instance="a.cnf", maxrss_kib=str(lim)),
                    certero_unsat(instance="b.cnf", verify_maxrss_kib=str(lim + 1)),
                    row(instance="c.cnf", maxrss_kib=str(lim + 1)),
                    row("minisat", instance="d.cnf", maxrss_kib=str(lim * 2)),
                ]))
            certero = scoring.read_combined_csv(path)["certero"]
        problems = mainrun.memory_problems(certero)
        self.assertEqual([i for i, _ in problems], ["b.cnf", "c.cnf"])
        self.assertIn("verify_maxrss_kib", problems[0][1])


class ProofColumnsTest(unittest.TestCase):
    def test_columns(self):
        rows = {
            "a.cnf": certero_unsat(instance="a.cnf"),
            "b.cnf": row(instance="b.cnf", answer="SAT", model_ok="1"),
            "c.cnf": certero_unsat(instance="c.cnf", verify_wall_s=""),
            "d.cnf": row(instance="d.cnf", proof_sha256=""),
            "e.cnf": row(instance="e.cnf", answer="NONE", proof_bytes="", proof_sha256=""),
        }
        problems = mainrun.proof_column_problems(rows)
        self.assertEqual([i for i, _ in problems], ["c.cnf", "d.cnf"])


NET_DEV = """Inter-|   Receive                                                |  Transmit
 face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed
    lo:    1234      10    0    0    0     0          0         0     1234      10    0    0    0     0       0          0
  eth0: 9999999   12345    0    0    0     0          0         0  8888888   23456    0    0    0     0       0          0
wlp3s0:0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
"""


class ConditionsTest(unittest.TestCase):
    FACTS = {"cpu_model": "AMD Ryzen 5 5600X 6-Core Processor", "kernel": "7.3.7-arch1-1",
             "governor": "powersave", "boost": "1", "compiler": "gcc (GCC) 16.2.1 20260101"}

    def test_net_dev(self):
        self.assertEqual(mainrun.parse_net_dev(NET_DEV), ["lo", "eth0", "wlp3s0"])
        only_lo = "\n".join(NET_DEV.splitlines()[:3]) + "\n"
        self.assertEqual(mainrun.parse_net_dev(only_lo), ["lo"])

    def test_record_format(self):
        rec = mainrun.conditions_record(self.FACTS, ["lo"], "2026-12-07T00:00:00Z",
                                        "2026-12-08T00:00:00Z")
        self.assertEqual(tuple(rec), mainrun.CONDITION_KEYS)
        self.assertEqual(set(rec), {"cpu_model", "kernel", "governor", "boost", "compiler",
                                    "network_interfaces", "isolation", "memory_limit_bytes",
                                    "time_limit_s", "verify_limit_s", "parallel_runs",
                                    "started", "finished"})
        self.assertEqual(rec["memory_limit_bytes"], 4 << 30)
        self.assertEqual((rec["time_limit_s"], rec["verify_limit_s"], rec["parallel_runs"]),
                         (600, 3000, 3))
        self.assertEqual(rec["isolation"], "unshare --user --map-current-user --net")
        self.assertEqual(rec["network_interfaces"], ["lo"])
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "conditions.json")
            mainrun.write_conditions(rec, path)
            with open(path) as f:
                back = json.load(f)
        self.assertEqual(back, rec)
        self.assertEqual(mainrun.check_conditions(back, self.FACTS), [])

    def test_check_detects_changes(self):
        rec = mainrun.conditions_record(self.FACTS, ["lo", "eth0"], "2026-12-07T00:00:00Z")
        rec["time_limit_s"] = 60
        facts = dict(self.FACTS, kernel="7.4.0-arch1-1")
        problems = " ".join(mainrun.check_conditions(rec, facts))
        for word in ("kernel", "time_limit_s", "network_interfaces", "finished"):
            self.assertIn(word, problems)
        del rec["cpu_model"]
        self.assertIn("missing key cpu_model", mainrun.check_conditions(rec, facts))


class MeasureOrderTest(unittest.TestCase):
    """measure_main with a fake run: §5.4 order, resumption and the free-disk check."""

    def configs(self, d):
        from bench.runner import RunConfig, SolverSpec
        binary = os.path.join(d, "fake-solver")
        with open(binary, "w") as f:
            f.write("#!/bin/sh\n")
        return {name: RunConfig(run="main", solver=SolverSpec(name, binary, "stdout"),
                                time_limit=600, verify_limit=3000, parallel=1,
                                runs_root=os.path.join(d, "runs"),
                                proofs_dir=os.path.join(d, "proofs"))
                for name in scoring.MAIN_SOLVERS}

    def test_order_and_resume(self):
        with tempfile.TemporaryDirectory() as d:
            cfgs = self.configs(d)
            files = [os.path.join(d, n) for n in ("b.cnf", "a.cnf")]
            seen = []

            def fake(cfg, cnf, expected):
                seen.append((os.path.basename(cnf), cfg.solver.name))
                return row(cfg.solver.name, os.path.basename(cnf))

            rows, low = mainrun.measure_main(cfgs, files, free_bytes=lambda: 1 << 40, run=fake)
            self.assertIsNone(low)
            order = list(scoring.MAIN_SOLVERS)
            self.assertEqual(seen, [("a.cnf", s) for s in order] + [("b.cnf", s) for s in order])
            seen.clear()
            mainrun.measure_main(cfgs, files, free_bytes=lambda: 1 << 40, run=fake)
            self.assertEqual(seen, [])

    def test_low_disk_stops(self):
        with tempfile.TemporaryDirectory() as d:
            cfgs = self.configs(d)
            seen = []

            def fake(cfg, cnf, expected):
                seen.append(cfg.solver.name)
                return row(cfg.solver.name, os.path.basename(cnf))

            rows, low = mainrun.measure_main(cfgs, [os.path.join(d, "a.cnf")],
                                             free_bytes=lambda: 49 << 30, run=fake)
            self.assertEqual(seen, [])
            self.assertEqual(low, 49 << 30)


if __name__ == "__main__":
    unittest.main()
