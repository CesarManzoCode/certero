"""Tests of bench/newbench.py (no network, no work/, no build/): GBD hashes of the versioned files,
the meta.db lookup on a SQLite file written here and the count of interesting instances."""
import os
import sqlite3
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from bench import newbench, pins  # noqa: E402
from bench.gbd import gbd_hash  # noqa: E402
from bench.runner import COLUMNS  # noqa: E402

NAME = "r340-1.cnf"
OTHER = "r340-2.cnf"


def row(solver, instance=NAME, **kw):
    r = dict.fromkeys(COLUMNS, "")
    r.update(instance=instance, solver=solver, expected="unsat", answer="UNKNOWN", exit_code="0",
             signal="0", time_limit_hit="0", wall_s="1.000", cpu_s="1.000", maxrss_kib="1000",
             verifier="none", verify_result="NA", model_ok="NA")
    r.update(kw)
    return r


def minisat_timeout(instance=NAME):
    return row("minisat", instance, answer="NONE", exit_code="-15", signal="15",
               time_limit_hit="1", wall_s="60.010")


def certero_verified(instance=NAME, wall="300.000"):
    return row("certero", instance, answer="UNSAT", exit_code="20", wall_s=wall,
               proof_bytes="10", proof_sha256="a" * 64, verifier="drat-trim",
               verify_result="VERIFIED", verify_wall_s="20.000", verify_maxrss_kib="2000")


class VersionedFiles(unittest.TestCase):
    def test_gbd_hashes_match_pins(self):
        self.assertEqual(len(pins.NEW_INSTANCES), 20)
        for seed, h, _answer, _wall in pins.NEW_INSTANCES:
            path = os.path.join(ROOT, "competition", "benchmarks", f"r340-{seed}.cnf")
            self.assertEqual(gbd_hash(path), h, path)

    def test_check_files(self):
        ok, errors = newbench.check_files()
        self.assertEqual((ok, errors), (20, []))

    def test_check_files_detects_missing(self):
        with tempfile.TemporaryDirectory() as d:
            ok, errors = newbench.check_files(d)
        self.assertEqual(ok, 0)
        self.assertEqual(len(errors), 20)


class MetaDb(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.db = os.path.join(self.tmp.name, "meta.db")
        con = sqlite3.connect(self.db)
        con.execute("CREATE TABLE features (hash UNIQUE NOT NULL, "
                    "result TEXT NOT NULL DEFAULT unknown)")
        con.execute("INSERT INTO features (hash, result) VALUES (?, 'sat')",
                    ("1c7cb9d5a47ec17241fa2694dcf85309",))
        con.execute("INSERT INTO features (hash, result) VALUES (?, 'unsat')",
                    ("0205e2dffaef93a90c239df31755f2e1",))
        con.commit()
        con.close()

    def tearDown(self):
        self.tmp.cleanup()

    def test_present_hash_is_detected(self):
        self.assertEqual(newbench.hashes_in_meta(self.db, ["1c7cb9d5a47ec17241fa2694dcf85309"]),
                         ["1c7cb9d5a47ec17241fa2694dcf85309"])

    def test_absent_hash_is_accepted(self):
        self.assertEqual(newbench.hashes_in_meta(self.db, ["86b766295d39fae4c7cfb96b92c8e758"]),
                         [])

    def test_mixed(self):
        hashes = [h for _s, h, _a, _w in pins.NEW_INSTANCES]
        self.assertEqual(newbench.hashes_in_meta(self.db, hashes),
                         ["1c7cb9d5a47ec17241fa2694dcf85309"])


class Interesting(unittest.TestCase):
    def test_timeout_and_certified_counts(self):
        self.assertEqual(newbench.interesting({NAME: minisat_timeout()},
                                              {NAME: certero_verified()}), [NAME])

    def test_minisat_within_60s_does_not_count(self):
        m = row("minisat", answer="UNSAT", exit_code="20", wall_s="59.000")
        self.assertEqual(newbench.interesting({NAME: m}, {NAME: certero_verified()}), [])

    def test_minisat_indet_counts_as_not_finished(self):
        m = row("minisat", answer="UNKNOWN", exit_code="0", wall_s="10.000")
        self.assertEqual(newbench.interesting({NAME: m}, {NAME: certero_verified()}), [NAME])

    def test_certero_without_certificate_does_not_count(self):
        for result in ("TIMEOUT", "REJECTED", "MEMOUT", "ERROR"):
            c = certero_verified()
            c["verify_result"] = result
            self.assertEqual(newbench.interesting({NAME: minisat_timeout()}, {NAME: c}), [],
                             result)
        sat_bad = row("certero", answer="SAT", exit_code="10", model_ok="0")
        self.assertEqual(newbench.interesting({NAME: minisat_timeout()}, {NAME: sat_bad}), [])

    def test_certero_sat_with_model_counts(self):
        c = row("certero", answer="SAT", exit_code="10", model_ok="1", wall_s="100.000")
        self.assertEqual(newbench.interesting({NAME: minisat_timeout()}, {NAME: c}), [NAME])

    def test_certero_over_limit_does_not_count(self):
        c = certero_verified(wall="3600.500")
        self.assertEqual(newbench.interesting({NAME: minisat_timeout()}, {NAME: c}), [])

    def test_missing_rows_do_not_count(self):
        self.assertEqual(newbench.interesting({}, {NAME: certero_verified()}), [])
        self.assertEqual(newbench.interesting({NAME: minisat_timeout()}, {}), [])

    def test_count_over_several(self):
        m = {NAME: minisat_timeout(), OTHER: minisat_timeout(OTHER)}
        c = {NAME: certero_verified(), OTHER: certero_verified(OTHER, wall="3605.000")}
        self.assertEqual(newbench.interesting(m, c), [NAME])

    def test_contradiction_with_annex_e(self):
        c = row("certero", instance=NAME, answer="SAT", exit_code="10", model_ok="1")
        self.assertEqual(len(newbench.contradictions({NAME: c})), 1)
        self.assertEqual(newbench.contradictions({NAME: certero_verified()}), [])


if __name__ == "__main__":
    unittest.main()
