"""Tests of bench/criteria.py on data written here (no network, no work/, no build/)."""
import os
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from bench import criteria  # noqa: E402
from bench.runner import COLUMNS  # noqa: E402

# m = 4 original clauses. Lemmas 5..9; deletion lines share IDs with additions (drat-trim writes
# deletions under the ID of the last added lemma) and line 8 has negative RAT hints.
LRAT = (b"5 1 2 0 1 2 0\n"
        b"5 d 1 0\n"
        b"6 -1 0 3 4 0\n"
        b"7 2 0 5 6 0\n"
        b"7 d 5 0\n"
        b"8 3 0 7 -2 4 -3 0\n"
        b"9 -3 0 2 3 0\n"
        b"9 d 2 3 0\n"
        b"10 0 9 6 -8 1 0\n")


def row(**kw):
    r = dict.fromkeys(COLUMNS, "")
    r.update(answer="UNKNOWN", expected="unknown", model_ok="NA", verify_result="NA")
    r.update(kw)
    return r


class AlterTest(unittest.TestCase):
    def test_removes_largest_cited_lemma_only(self):
        altered, removed = criteria.alter_lrat(LRAT, 4)
        # Hints of the empty clause: 9, 6, -8 (cites 8), 1 -> largest ID above 4 is 9.
        self.assertEqual(removed, 9)
        lines = LRAT.splitlines(keepends=True)
        self.assertEqual(altered, b"".join(l for l in lines if l != b"9 -3 0 2 3 0\n"))
        self.assertIn(b"9 d 2 3 0\n", altered)
        self.assertEqual(len(altered.splitlines()), len(lines) - 1)

    def test_negative_hint_counts_as_its_id(self):
        data = LRAT.replace(b"10 0 9 6 -8 1 0\n", b"10 0 6 -8 1 0\n")
        altered, removed = criteria.alter_lrat(data, 4)
        self.assertEqual(removed, 8)
        self.assertNotIn(b"8 3 0 7 -2 4 -3 0\n", altered)
        self.assertEqual(len(altered.splitlines()), len(data.splitlines()) - 1)

    def test_deletion_line_with_target_id_is_kept(self):
        data = LRAT.replace(b"10 0 9 6 -8 1 0\n", b"10 0 7 6 1 0\n")
        altered, removed = criteria.alter_lrat(data, 4)
        self.assertEqual(removed, 7)
        self.assertNotIn(b"7 2 0 5 6 0\n", altered)
        self.assertIn(b"7 d 5 0\n", altered)

    def test_only_originals_cited_is_an_error(self):
        with self.assertRaises(ValueError):
            criteria.alter_lrat(b"5 1 0 1 2 0\n6 0 1 2 3 0\n", 4)

    def test_no_empty_clause_is_an_error(self):
        with self.assertRaises(ValueError):
            criteria.alter_lrat(b"5 1 0 1 2 0\n", 4)


class DimacsTest(unittest.TestCase):
    def test_count_incorrect(self):
        rows = [
            row(instance="a.cnf", expected="sat", answer="SAT", model_ok="1"),
            row(instance="b.cnf", expected="unsat", answer="SAT", model_ok="1"),
            row(instance="c.cnf", expected="unsat", answer="UNSAT", verify_result="TIMEOUT"),
            row(instance="d.cnf", expected="sat", answer="UNKNOWN"),
            row(instance="e.cnf", expected="unsat", answer="UNSAT", verify_result="VERIFIED"),
            row(instance="f.cnf", expected="sat", answer="SAT", model_ok="0"),
            row(instance="g.cnf", expected="sat", answer="UNSAT", verify_result="VERIFIED"),
        ]
        bad = criteria.count_incorrect(rows)
        self.assertEqual([i for i, _ in bad], ["b.cnf", "c.cnf", "f.cnf", "g.cnf"])

    def test_expected_by_plain_name(self):
        exp = criteria.dimacs_expected()
        self.assertEqual(len(exp), 240)
        self.assertEqual(exp["aim-100-1_6-no-1.cnf"], "unsat")


class DiffTest(unittest.TestCase):
    def by_solver(self, answers):
        """answers: {instance: (certero row kwargs, kissat answer, cadical answer)}."""
        out = {s: [] for s in criteria.DIFF_SOLVERS}
        for inst, (c, k, d) in answers.items():
            out["certero"].append(row(instance=inst, **c))
            out["kissat"].append(row(instance=inst, answer=k))
            out["cadical"].append(row(instance=inst, answer=d))
        return out

    def test_count_disagreements(self):
        data = self.by_solver({
            "r50-1.cnf": (dict(answer="SAT", model_ok="1"), "SAT", "SAT"),
            "r100-2.cnf": (dict(answer="UNSAT", verify_result="VERIFIED"), "UNSAT", "UNSAT"),
            "r150-3.cnf": (dict(answer="SAT", model_ok="1"), "UNSAT", "UNSAT"),
            "r200-4.cnf": (dict(answer="UNSAT", verify_result="VERIFIED"), "UNSAT", "UNKNOWN"),
            "r50-5.cnf": (dict(answer="UNKNOWN"), "SAT", "SAT"),
            "r100-6.cnf": (dict(answer="UNSAT", verify_result="REJECTED"), "UNSAT", "UNSAT"),
            "r150-7.cnf": (dict(answer="SAT", model_ok="0"), "SAT", "SAT"),
            "r200-8.cnf": (dict(answer="SAT", model_ok="1"), "SAT", "UNSAT"),
        })
        bad = criteria.count_disagreements(data)
        self.assertEqual(sorted(i for i, _ in bad),
                         sorted(["r150-3.cnf", "r200-4.cnf", "r50-5.cnf", "r100-6.cnf",
                                 "r150-7.cnf", "r200-8.cnf"]))

    def test_missing_row_is_a_disagreement(self):
        data = self.by_solver({"r50-1.cnf": (dict(answer="SAT", model_ok="1"), "SAT", "SAT")})
        data["cadical"] = []
        self.assertEqual([i for i, _ in criteria.count_disagreements(data)], ["r50-1.cnf"])

    def test_instances_of_d13(self):
        inst = criteria.diff_instances()
        self.assertEqual(len(inst), 1000)
        self.assertEqual(inst[:5], [(50, 1), (100, 2), (150, 3), (200, 4), (50, 5)])
        self.assertEqual(inst[-1], (200, 1000))


if __name__ == "__main__":
    unittest.main()
