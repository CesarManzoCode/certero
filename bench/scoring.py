"""Solved instances and PAR-2 of the Main 2025 measurement (vault/CONTRACT.md §5.7).

Shared by the criteria of bench.mainrun (K2) and by `report` (K3), so both count the same rows.

- certero solves an instance with a SAT answer whose model_ok is 1, or an UNSAT answer whose
  verify_result is VERIFIED, within the limits: no signal, time_limit_hit 0 and wall_s at most
  the solver limit. An UNSAT whose verification did not finish (TIMEOUT, MEMOUT, ERROR) is not
  solved.
- A reference solves an instance with a SAT answer whose model is accepted, or with an UNSAT
  answer, within the same limits and without contradicting the `result` of GBD (annex A).
- PAR-2 of a solver: over every instance of the set, wall_s if solved, otherwise 2 · limit. A
  missing row counts as not solved.
"""
import csv

from bench import pins
from bench.runner import COLUMNS, LIMITS

MAIN_LIMIT_S = LIMITS["main"][0]
MAIN_SOLVERS = ("certero", "minisat", "glucose", "cadical", "kissat")
MAIN_EXPECTED = {h: result for h, result, _family, _size in pins.MAIN_INSTANCES}
MAIN_NAMES = tuple(sorted(h + ".cnf" for h in MAIN_EXPECTED))


def expected_of(instance):
    """`result` of annex A for a Main file name (<hash>.cnf); unknown outside annex A."""
    h = instance[:-4] if instance.endswith(".cnf") else instance
    return MAIN_EXPECTED.get(h, "unknown")


def within_limits(row, limit=MAIN_LIMIT_S):
    """The solver ended by itself (no signal, not killed) in at most `limit` seconds of wall."""
    try:
        wall = float(row["wall_s"])
    except (KeyError, ValueError):
        return False
    return row.get("signal") == "0" and row.get("time_limit_hit") == "0" and wall <= limit


def is_solved(row, limit=MAIN_LIMIT_S, expected=None):
    """§5.7 for one runs.csv row. `expected` (sat, unsat or unknown) defaults to annex A, then to
    the row's own `expected` column."""
    if not within_limits(row, limit):
        return False
    answer = row.get("answer")
    if row.get("solver") == "certero":
        if answer == "SAT":
            return row.get("model_ok") == "1"
        if answer == "UNSAT":
            return row.get("verify_result") == "VERIFIED"
        return False
    if expected is None:
        expected = expected_of(row.get("instance", ""))
        if expected == "unknown":
            expected = row.get("expected", "unknown")
    if answer == "SAT":
        return row.get("model_ok") == "1" and expected != "unsat"
    if answer == "UNSAT":
        return expected != "sat"
    return False


def solved_count(rows, limit=MAIN_LIMIT_S):
    """Number of solved rows; `rows` maps instance -> row (or is any iterable of rows)."""
    values = rows.values() if isinstance(rows, dict) else rows
    return sum(1 for r in values if is_solved(r, limit))


def par2(rows, names=MAIN_NAMES, limit=MAIN_LIMIT_S):
    """PAR-2 of one solver: `rows` maps instance -> row; every name of `names` is scored."""
    total = 0.0
    for name in names:
        r = rows.get(name)
        total += float(r["wall_s"]) if r is not None and is_solved(r, limit) else 2.0 * limit
    return total


def read_combined_csv(path):
    """Rows of a CSV with the format of results/main2025.csv (one header, rows of every solver),
    as {solver: {instance: row}}. Raise ValueError on a different header or a short row."""
    out = {}
    with open(path, newline="") as f:
        r = csv.reader(f)
        if tuple(next(r, ())) != COLUMNS:
            raise ValueError(f"{path}: header is not the runs.csv header")
        for n, raw in enumerate(r, start=2):
            if len(raw) != len(COLUMNS):
                raise ValueError(f"{path}: line {n} has {len(raw)} fields")
            row = dict(zip(COLUMNS, raw))
            out.setdefault(row["solver"], {})[row["instance"]] = row
    return out
