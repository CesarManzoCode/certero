"""Tests of build/certero (built by `make test` before the Python tests) on inputs with an empty clause."""
import os
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CERTERO = os.path.join(ROOT, "build", "certero")


def pigeonhole_3_2():
    """3 pigeons, 2 holes: unsatisfiable, and unit propagation alone finds no conflict."""
    var = lambda i, j: 2 * (i - 1) + j  # noqa: E731
    clauses = [[var(i, 1), var(i, 2)] for i in range(1, 4)]
    for j in (1, 2):
        for i in range(1, 4):
            for k in range(i + 1, 4):
                clauses.append([-var(i, j), -var(k, j)])
    return 6, clauses


def propagates_to_conflict(clauses, assignment):
    """Unit propagation from `assignment` (a set of true literals); True on a conflict."""
    assignment = set(assignment)
    changed = True
    while changed:
        changed = False
        for c in clauses:
            if any(l in assignment for l in c):
                continue
            free = [l for l in c if -l not in assignment]
            if not free:
                return True
            if len(free) == 1:
                assignment.add(free[0])
                changed = True
    return False


def rup_refutes(formula, proof_text):
    """Checks a text DRAT proof by RUP only, ignoring deletions (which only weakens the formula).

    True if every added clause is RUP and the proof adds the empty clause."""
    clauses = [list(c) for c in formula]
    for line in proof_text.splitlines():
        tokens = line.split()
        if not tokens or tokens[0] == "d":
            continue
        lits = [int(t) for t in tokens]
        assert lits[-1] == 0
        lemma = lits[:-1]
        if not propagates_to_conflict(clauses, {-l for l in lemma}):
            return False
        if not lemma:
            return True
        clauses.append(lemma)
    return False


class EmptyInputClauseTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def run_certero(self, text, *options):
        cnf = os.path.join(self.tmp.name, "f.cnf")
        proof = os.path.join(self.tmp.name, "f.drat")
        with open(cnf, "w") as f:
            f.write(text)
        p = subprocess.run([CERTERO, "--proof-format=text", *options, cnf, proof],
                           stdout=subprocess.PIPE, text=True)
        with open(proof) as f:
            return p.returncode, p.stdout, f.read()

    def test_empty_clause_beyond_header_count_rest_unsat(self):
        # Like SATLIB's pret*.cnf: a final `0` line past the header's count. A verifier that
        # reads only the declared clauses needs a refutation of those clauses.
        nvars, clauses = pigeonhole_3_2()
        body = "".join(" ".join(map(str, c)) + " 0\n" for c in clauses)
        text = f"p cnf {nvars} {len(clauses)}\n{body}0\n"
        for options in ((), ("--no-preprocess",)):
            rc, out, proof = self.run_certero(text, *options)
            self.assertEqual(rc, 20, options)
            self.assertIn("s UNSATISFIABLE\n", out)
            self.assertEqual(proof.splitlines()[-1], "0")
            self.assertTrue(rup_refutes(clauses, proof), options)

    def test_empty_clause_with_satisfiable_rest(self):
        text = "p cnf 2 3\n1 2 0\n0\n-1 0\n"
        for options in ((), ("--no-preprocess",)):
            rc, out, proof = self.run_certero(text, *options)
            self.assertEqual(rc, 20, options)
            self.assertIn("s UNSATISFIABLE\n", out)
            self.assertNotIn("\nv ", out)
            self.assertEqual(proof.splitlines()[-1], "0")
            self.assertTrue(rup_refutes([[1, 2], [], [-1]], proof), options)


if __name__ == "__main__":
    unittest.main()
