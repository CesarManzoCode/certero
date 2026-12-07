"""Certification subcommands over SATLIB (vault/CONTRACT.md §5.1): format, modelcheck-selftest,
uf20, rnd50, rnd100, rnd250, verified and determinism.

Each one builds build/certero with `make` if it is missing, fetches the instances and builds the
checkers if they are missing, runs certero through bench.runner (reusing matching rows) and
prints its exact verdict as the last line.
"""
import os
import shutil
import subprocess
import sys
import tempfile

from bench import pins
from bench.build import build_one, checker_binary, missing_programs
from bench.common import EXIT_FAIL, EXIT_PASS, EXIT_SYSTEM, INSTANCES, ROOT, WORK, note, verdict
from bench.fetch import fetch_all
from bench.runner import (CERTERO, LIMITS, MODELCHECK, RunConfig, certero_spec, run_set,
                          stem_of)


class Missing(Exception):
    """A prerequisite failed; `code` is EXIT_FAIL or EXIT_SYSTEM."""

    def __init__(self, msg, code=EXIT_FAIL):
        super().__init__(msg)
        self.code = code


def set_files(set_name):
    d = os.path.join(INSTANCES, set_name)
    try:
        return sorted(os.path.join(d, n) for n in os.listdir(d) if n.endswith(".cnf"))
    except OSError:
        return []


def ensure_certero():
    if os.access(CERTERO, os.X_OK):
        return
    if missing_programs(["make", "gcc"]):
        raise Missing("missing programs: " + " ".join(missing_programs(["make", "gcc"])), EXIT_SYSTEM)
    sys.stdout.flush()
    rc = subprocess.run(["make"], cwd=ROOT, stdout=sys.stderr).returncode
    if rc != 0 or not os.access(CERTERO, os.X_OK):
        raise Missing(f"make exited {rc}")


def ensure_sets(sets):
    if all(len(set_files(s)) == pins.SET_SIZES[s] for s in sets):
        return
    for e in fetch_all():
        note(e)
    for s in sets:
        n = len(set_files(s))
        if n != pins.SET_SIZES[s]:
            raise Missing(f"{s}: {n} instances, expected {pins.SET_SIZES[s]}")


def ensure_checkers(names):
    todo = [n for n in names if not os.access(checker_binary(n), os.X_OK)]
    if not todo:
        return
    missing = missing_programs(["gcc", "cc", "make"])
    if missing:
        raise Missing("missing programs: " + " ".join(missing), EXIT_SYSTEM)
    for n in todo:
        err = build_one(n, pins.CHECKERS[n], checker_binary(n))
        if err:
            raise Missing(err)


def expected_of(name):
    """uf* instances are satisfiable and uuf* unsatisfiable (SATLIB naming)."""
    if name.startswith("uuf"):
        return "unsat"
    if name.startswith("uf"):
        return "sat"
    return "unknown"


def run_certero(run, sets, verifier="drat-trim"):
    """Run certero over the instances of `sets` into work/runs/<run>/certero/; return the rows."""
    time_limit, verify_limit = LIMITS[run]
    cfg = RunConfig(run=run, solver=certero_spec(time_limit), time_limit=time_limit,
                    verify_limit=verify_limit, verifier=verifier)
    files = [p for s in sets for p in set_files(s)]
    return run_set(cfg, files, expected_of)


def prepare(sets, checkers=("drat-trim",)):
    ensure_certero()
    ensure_sets(sets)
    ensure_checkers(checkers)


def certified(row):
    """An instance counts only if the answer is the expected one and it is certified."""
    if row["signal"] != "0" or row["time_limit_hit"] != "0":
        return False
    if row["expected"] == "sat":
        return row["answer"] == "SAT" and row["model_ok"] == "1"
    if row["expected"] == "unsat":
        return row["answer"] == "UNSAT" and row["verify_result"] == "VERIFIED"
    return False


def report_failures(rows, ok, limit=10):
    bad = [r for r in rows if not ok(r)]
    for r in bad[:limit]:
        note(f"{r['instance']}: answer {r['answer']}, signal {r['signal']}, "
             f"time_limit_hit {r['time_limit_hit']}, model_ok {r['model_ok']}, "
             f"verify_result {r['verify_result']}")
    if len(bad) > limit:
        note(f"... and {len(bad) - limit} more")


def certified_command(label, runs):
    """Shared body of uf20, rnd50, rnd100 and rnd250: `runs` is a list of (run, set) pairs."""
    sets = [s for _r, s in runs]
    total = sum(pins.SET_SIZES[s] for s in sets)
    try:
        prepare(sets)
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA {label} 0/{total}", e.code)
    rows = [row for run, s in runs for row in run_certero(run, [s])]
    report_failures(rows, certified)
    ok = sum(1 for r in rows if certified(r))
    word = "PASA" if ok == total else "FALLA"
    return verdict(f"{word} {label} {ok}/{total}", EXIT_PASS if ok == total else EXIT_FAIL)


def cmd_uf20(argv):
    return certified_command("uf20", [("uf20", "uf20")])


def cmd_rnd50(argv):
    return certified_command("50", [("uf50", "uf50"), ("uuf50", "uuf50")])


def cmd_rnd100(argv):
    return certified_command("100", [("uf100", "uf100"), ("uuf100", "uuf100")])


def cmd_rnd250(argv):
    return certified_command("250", [("uf250", "uf250"), ("uuf250", "uuf250")])


def cnf_nvars(path):
    with open(path, "rb") as f:
        for raw in f:
            toks = raw.split()
            if toks and toks[0] == b"p" and len(toks) >= 3:
                return int(toks[2])
    raise ValueError(f"{path}: no header")


def output_format_error(data, nvars, exit_code):
    """None if `data` (raw stdout) follows the output format of §2 for a formula with `nvars`
    variables and `exit_code` matches the answer; otherwise the reason."""
    lines = data.split(b"\n")
    if lines and lines[-1] == b"":
        lines.pop()
    s_lines, v_lines = [], []
    for i, line in enumerate(lines, 1):
        if line == b"c" or line.startswith(b"c "):
            continue
        if line.startswith(b"s "):
            s_lines.append(line)
        elif line.startswith(b"v "):
            v_lines.append(line)
        else:
            return f"line {i} is not a c, s or v line"
    if len(s_lines) != 1:
        return f"{len(s_lines)} s lines"
    codes = {b"s SATISFIABLE": 10, b"s UNSATISFIABLE": 20, b"s UNKNOWN": 0}
    if s_lines[0] not in codes:
        return "unknown s line"
    if codes[s_lines[0]] != exit_code:
        return f"exit code {exit_code} for {s_lines[0].decode()}"
    if s_lines[0] != b"s SATISFIABLE":
        return "v lines without SAT answer" if v_lines else None
    if not v_lines:
        return "SAT without v lines"
    lits = []
    for line in v_lines:
        if len(line) > 4096:
            return "v line longer than 4096 characters"
        try:
            lits.extend(int(t) for t in line.split()[1:])
        except ValueError:
            return "non-integer token in v line"
    if not v_lines[-1].endswith(b" 0") or lits.count(0) != 1:
        return "the 0 terminator is not exactly at the end of the last v line"
    vars_ = sorted(abs(x) for x in lits[:-1])
    if vars_ != list(range(1, nvars + 1)):
        return "v lines do not give exactly one literal per variable 1..n"
    return None


def cmd_format(argv):
    total = pins.SET_SIZES["uf20"]
    try:
        prepare(["uf20"])
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA formato 0/{total}", e.code)
    rows = run_certero("uf20", ["uf20"])
    run_dir = os.path.join(WORK, "runs", "uf20", "certero")
    inst_dir = os.path.join(INSTANCES, "uf20")
    ok = 0
    shown = 0
    for r in rows:
        try:
            with open(os.path.join(run_dir, stem_of(r["instance"]) + ".out"), "rb") as f:
                data = f.read()
            err = output_format_error(data, cnf_nvars(os.path.join(inst_dir, r["instance"])),
                                      int(r["exit_code"]))
        except (OSError, ValueError) as e:
            err = str(e)
        if err is None:
            ok += 1
        elif shown < 10:
            note(f"{r['instance']}: {err}")
            shown += 1
    word = "PASA" if ok == total else "FALLA"
    return verdict(f"{word} formato {ok}/{total}", EXIT_PASS if ok == total else EXIT_FAIL)


def read_clauses(path):
    clauses, cur = [], []
    with open(path, "rb") as f:
        for raw in f:
            toks = raw.split()
            if not toks or toks[0][:1] in (b"c", b"p"):
                continue
            for t in toks:
                lit = int(t)
                if lit == 0:
                    clauses.append(cur)
                    cur = []
                else:
                    cur.append(lit)
    if cur:
        clauses.append(cur)
    return clauses


def read_model_lits(path):
    lits = []
    with open(path, "rb") as f:
        for raw in f:
            toks = raw.split()
            if toks and toks[0] == b"v":
                lits.extend(int(t) for t in toks[1:] if t != b"0")
    return lits


def altered_model(clauses, lits):
    """Flip one literal so that some clause becomes false: the first clause (in file order) with
    exactly one true literal loses it. None if every clause has two or more true literals."""
    true = set(lits)
    for c in clauses:
        sat = [l for l in c if l in true]
        if len(sat) == 1:
            return [-l if l == sat[0] else l for l in lits]
    return None


def modelcheck_says(cnf, output):
    p = subprocess.run([sys.executable, MODELCHECK, cnf, output], stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode(errors="replace").strip()


def cmd_modelcheck_selftest(argv):
    want = 100
    try:
        prepare(["uf20"])
    except Missing as e:
        note(str(e))
        return verdict("FALLA comprobador 0 aceptados 0 rechazados", e.code)
    rows = run_certero("uf20", ["uf20"])
    run_dir = os.path.join(WORK, "runs", "uf20", "certero")
    inst_dir = os.path.join(INSTANCES, "uf20")
    pairs = []
    for r in rows:
        if len(pairs) == want:
            break
        if r["answer"] != "SAT":
            continue
        cnf = os.path.join(inst_dir, r["instance"])
        out = os.path.join(run_dir, stem_of(r["instance"]) + ".out")
        altered = altered_model(read_clauses(cnf), read_model_lits(out))
        if altered is not None:
            pairs.append((cnf, out, altered))
    accepted = rejected = 0
    os.makedirs(WORK, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="modelcheck-selftest-", dir=WORK)
    try:
        for i, (cnf, out, altered) in enumerate(pairs):
            rc, msg = modelcheck_says(cnf, out)
            if rc == 0 and msg == "MODEL OK":
                accepted += 1
            else:
                note(f"{os.path.basename(cnf)}: correct model not accepted: {msg}")
            bad = os.path.join(tmp, f"{i}.out")
            with open(bad, "w") as f:
                f.write("s SATISFIABLE\nv " + " ".join(map(str, altered)) + " 0\n")
            rc, msg = modelcheck_says(cnf, bad)
            if rc == 1 and msg.startswith("MODEL BAD "):
                rejected += 1
            else:
                note(f"{os.path.basename(cnf)}: altered model not rejected: {msg}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if len(pairs) < want:
        note(f"only {len(pairs)} alterable SAT models in uf20")
    ok = accepted == want and rejected == want
    word = "PASA" if ok else "FALLA"
    return verdict(f"{word} comprobador {accepted} aceptados {rejected} rechazados",
                   EXIT_PASS if ok else EXIT_FAIL)


def cmd_verified(argv):
    total = pins.SET_SIZES["uuf50"]
    try:
        prepare(["uuf50"], ("drat-trim", "cake_lpr"))
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA verificado 0/{total}", e.code)
    rows = run_certero("uuf50-cake", ["uuf50"], verifier="cake_lpr")

    def good(r):
        return certified(r) and r["verifier"] == "cake_lpr"

    report_failures(rows, good)
    ok = sum(1 for r in rows if good(r))
    word = "PASA" if ok == total else "FALLA"
    return verdict(f"{word} verificado {ok}/{total}", EXIT_PASS if ok == total else EXIT_FAIL)


def cmd_determinism(argv):
    total = pins.SET_SIZES["uuf50"]
    try:
        prepare(["uuf50"])
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA determinismo 0/{total}", e.code)
    first = {r["instance"]: r for r in run_certero("uuf50", ["uuf50"])}
    second = run_certero("uuf50-rep", ["uuf50"])
    ok = 0
    shown = 0
    for r in second:
        a = first.get(r["instance"])
        same = (a is not None and r["answer"] == a["answer"] and r["answer"] in ("SAT", "UNSAT")
                and r["proof_sha256"] != "" and r["proof_sha256"] == a["proof_sha256"]
                and r["time_limit_hit"] == "0" and a["time_limit_hit"] == "0")
        if same:
            ok += 1
        elif shown < 10:
            note(f"{r['instance']}: answers {a and a['answer']} / {r['answer']}, proofs "
                 f"{a and a['proof_sha256']} / {r['proof_sha256']}")
            shown += 1
    word = "PASA" if ok == total else "FALLA"
    return verdict(f"{word} determinismo {ok}/{total}", EXIT_PASS if ok == total else EXIT_FAIL)
