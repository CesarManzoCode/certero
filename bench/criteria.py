"""Remaining K1 criteria (vault/CONTRACT.md §5.1): dimacs (C09), reject (C10) and diff (C12).

- dimacs: certero over the 240 DIMACS files of SATLIB with 300 s and 3000 s of verification; an
  answer is incorrect if it contradicts annex C or is not certified; UNKNOWN is not incorrect.
- reject: §5.6. certero writes a text proof of each of the first 20 uuf50 files (byte order),
  drat-trim -L turns it into LRAT, the fixed alteration removes one cited lemma and cake_lpr must
  accept the original and not the altered file. Proofs, LRAT files and logs stay in
  work/runs/reject/certero/.
- diff: annex D / D13. 1000 random 3-SAT files, certero, Kissat and CaDiCaL with 60 s; any
  different answer, any answer that is not SAT/UNSAT or any uncertified certero answer is a
  disagreement.
"""
import csv
import importlib.util
import io
import os
import threading
from concurrent.futures import ThreadPoolExecutor

from bench import pins
from bench.build import build_one, missing_programs, ref_binary
from bench.certify import (Missing, ensure_certero, ensure_checkers, prepare, set_files)
from bench.common import EXIT_FAIL, EXIT_PASS, EXIT_SYSTEM, INSTANCES, ROOT, note, verdict
from bench.fetch import write_if_changed
from bench.runner import (COLUMNS, LIMITS, RunConfig, certero_spec, classify_cake_lpr,
                          classify_drat_trim, measure, parse_answer, prepare_dir, proof_stats,
                          read_text, reference_spec, run_set, stem_of, write_rows, _remove)


def certified_answer(row):
    """A SAT answer needs model_ok = 1 and an UNSAT answer verify_result = VERIFIED."""
    if row["answer"] == "SAT":
        return row["model_ok"] == "1"
    if row["answer"] == "UNSAT":
        return row["verify_result"] == "VERIFIED"
    return False


# ---------------------------------------------------------------- dimacs (C09)

def dimacs_expected():
    """Annex C keyed by plain file name (the bench extracts the set with flat names)."""
    return {key.split("/", 1)[1]: status for key, status in pins.DIMACS_EXPECTED.items()}


def dimacs_incorrect(row):
    """None if the row is not an incorrect answer, otherwise the reason. Only SAT and UNSAT are
    answers: UNKNOWN (and no answer at all) is never incorrect here."""
    answer = row["answer"]
    if answer not in ("SAT", "UNSAT"):
        return None
    if answer.lower() != row["expected"]:
        return f"answer {answer} contradicts annex C ({row['expected']})"
    if not certified_answer(row):
        return (f"answer {answer} not certified (model_ok {row['model_ok']}, "
                f"verify_result {row['verify_result']})")
    return None


def count_incorrect(rows):
    """List of (instance, reason) for the incorrect rows, in row order."""
    out = []
    for r in rows:
        reason = dimacs_incorrect(r)
        if reason is not None:
            out.append((r["instance"], reason))
    return out


def cmd_dimacs(argv):
    try:
        prepare(["dimacs"])
    except Missing as e:
        note(str(e))
        return verdict("FALLA dimacs incorrectas=0", e.code)
    expected = dimacs_expected()
    time_limit, verify_limit = LIMITS["dimacs"]
    cfg = RunConfig(run="dimacs", solver=certero_spec(time_limit), time_limit=time_limit,
                    verify_limit=verify_limit)
    rows = run_set(cfg, set_files("dimacs"), lambda name: expected.get(name, "unknown"))
    bad = count_incorrect(rows)
    for inst, reason in bad:
        note(f"{inst}: {reason}")
    if bad:
        return verdict(f"FALLA dimacs incorrectas={len(bad)}", EXIT_FAIL)
    return verdict("PASA dimacs incorrectas=0", EXIT_PASS)


# ---------------------------------------------------------------- reject (C10)

REJECT_COUNT = 20
REJECT_HEADER = ("instance", "answer", "lrat", "removed_id", "orig", "altered")


def alter_lrat(data, m):
    """The alteration of §5.6 on the bytes of an LRAT file.

    Take the last addition line that derives the empty clause (`<id> 0 <hints> 0`), the largest
    clause ID above `m` among its hints (a RAT hint -x cites clause x) and remove the addition
    line with that ID. Deletion lines (`<id> d ... 0`) are never removed, even with the same ID;
    every other line is kept byte for byte. Return (altered bytes, removed ID); ValueError if
    there is no such line.
    """
    lines = data.splitlines(keepends=True)
    empty = None
    for i, raw in enumerate(lines):
        toks = raw.split()
        if len(toks) >= 3 and toks[1] == b"0" and toks[0].isdigit():
            empty = i
    if empty is None:
        raise ValueError("no line derives the empty clause")
    toks = lines[empty].split()
    if toks[-1] != b"0":
        raise ValueError("the empty clause line does not end with 0")
    cited = [abs(int(t)) for t in toks[2:-1]]
    lemmas = [c for c in cited if c > m]
    if not lemmas:
        raise ValueError(f"the empty clause cites no ID above {m}")
    target = str(max(lemmas)).encode()
    hits = [i for i, raw in enumerate(lines)
            if raw.split()[:1] == [target] and raw.split()[1:2] != [b"d"]]
    if len(hits) != 1:
        raise ValueError(f"{len(hits)} addition lines with ID {target.decode()}")
    del lines[hits[0]]
    return b"".join(lines), int(target)


def cnf_nclauses(path):
    """Clause count of the `p cnf V C` header (the m of §5.6)."""
    with open(path, "rb") as f:
        for raw in f:
            toks = raw.split()
            if toks and toks[0] == b"p" and len(toks) >= 4:
                return int(toks[3])
    raise ValueError(f"{path}: no header")


def reject_counts(row):
    """A rejection counts when cake_lpr verifies the original LRAT and not the altered one."""
    return row["orig"] == "VERIFIED" and row["altered"] != "VERIFIED"


def cake_argv(cfg, cnf, lrat):
    return [cfg.cake_lpr, "--CML_HEAP_SIZE=2048", "--CML_STACK_SIZE=512", cnf, lrat]


def reject_one(cfg, cnf):
    """Run the §5.6 chain on one instance; return (runs.csv row, reject.csv row)."""
    instance = os.path.basename(cnf)
    stem = stem_of(instance)
    p = {k: os.path.join(cfg.run_dir, stem + suffix) for k, suffix in (
        ("out", ".out"), ("err", ".err"), ("drat", ".drat"), ("lratlog", ".lrat.vlog"),
        ("orig", ".orig.lrat"), ("altered", ".altered.lrat"), ("ovlog", ".orig.vlog"),
        ("avlog", ".altered.vlog"))}
    for path in p.values():
        _remove(path)
    m = measure(cfg.solver.argv(cnf, p["drat"], None), p["out"], p["err"], cfg.kill_after,
                cfg.memory_limit)
    answer = parse_answer(p["out"], "certero")
    row = dict.fromkeys(COLUMNS, "")
    row.update(instance=instance, solver=cfg.solver.name, solver_sha256=cfg.sha(cfg.solver.binary),
               expected="unsat", answer=answer, exit_code=str(m.exit_code), signal=str(m.signal),
               time_limit_hit=str(m.time_limit_hit), wall_s=f"{m.wall_s:.3f}",
               cpu_s=f"{m.cpu_s:.3f}", maxrss_kib=str(m.maxrss_kib), verifier="none",
               verify_result="NA", model_ok="NA")
    rej = dict(instance=instance, answer=answer, lrat="NA", removed_id="", orig="NA", altered="NA")
    if answer != "UNSAT" or not os.path.exists(p["drat"]):
        return row, rej
    size, digest = proof_stats(p["drat"])
    row.update(proof_bytes=str(size), proof_sha256=digest, verifier="cake_lpr")
    mc = measure([cfg.drat_trim, cnf, p["drat"], "-L", p["orig"]], p["lratlog"], None,
                 cfg.verify_limit, cfg.memory_limit)
    rej["lrat"] = classify_drat_trim(read_text(p["lratlog"]), mc.time_limit_hit == 1)
    if rej["lrat"] == "VERIFIED" and not os.path.exists(p["orig"]):
        rej["lrat"] = "ERROR"
    wall, rss = mc.wall_s, mc.maxrss_kib
    if rej["lrat"] != "VERIFIED":
        row.update(verify_result=rej["lrat"], verify_wall_s=f"{wall:.3f}",
                   verify_maxrss_kib=str(rss))
        return row, rej
    try:
        with open(p["orig"], "rb") as f:
            altered, removed = alter_lrat(f.read(), cnf_nclauses(cnf))
    except ValueError as e:
        note(f"{instance}: {e}")
        altered, removed = None, ""
    if altered is not None:
        with open(p["altered"], "wb") as f:
            f.write(altered)
    rej["removed_id"] = str(removed)
    for key, lrat, vlog in (("orig", p["orig"], p["ovlog"]), ("altered", p["altered"], p["avlog"])):
        if not os.path.exists(lrat):
            rej[key] = "ERROR"
            continue
        mk = measure(cake_argv(cfg, cnf, lrat), vlog, None, cfg.verify_limit, cfg.memory_limit)
        rej[key] = classify_cake_lpr(read_text(vlog), mk.exit_code, mk.signal,
                                     mk.time_limit_hit == 1)
        if key == "orig":
            wall += mk.wall_s
            rss = max(rss, mk.maxrss_kib)
    row.update(verify_result=rej["orig"], verify_wall_s=f"{wall:.3f}", verify_maxrss_kib=str(rss))
    return row, rej


def read_reject_rows(path):
    try:
        with open(path, newline="") as f:
            r = csv.reader(f)
            if tuple(next(r, ())) != REJECT_HEADER:
                return {}
            return {row[0]: dict(zip(REJECT_HEADER, row)) for row in r
                    if len(row) == len(REJECT_HEADER)}
    except OSError:
        return {}


def write_reject_rows(path, rows):
    buf = io.StringIO()
    w = csv.writer(buf, lineterminator="\n")
    w.writerow(REJECT_HEADER)
    for inst in sorted(rows):
        w.writerow([rows[inst][c] for c in REJECT_HEADER])
    with open(path + ".part", "w", newline="") as f:
        f.write(buf.getvalue())
    os.replace(path + ".part", path)


def cmd_reject(argv):
    total = REJECT_COUNT
    try:
        prepare(["uuf50"], ("drat-trim", "cake_lpr"))
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA rechazo 0/{total}", e.code)
    files = sorted(set_files("uuf50"), key=lambda p: os.path.basename(p).encode())[:total]
    time_limit, verify_limit = LIMITS["reject"]
    cfg = RunConfig(run="reject", solver=certero_spec(time_limit, ("--proof-format=text",)),
                    time_limit=time_limit, verify_limit=verify_limit, verifier="cake_lpr")
    # prepare_dir empties the directory (reject.csv included) when meta.json changed.
    runs = prepare_dir(cfg)
    rej_path = os.path.join(cfg.run_dir, "reject.csv")
    rejs = read_reject_rows(rej_path)
    todo = [p for p in files
            if os.path.basename(p) not in rejs or os.path.basename(p) not in runs]
    lock = threading.Lock()

    def job(cnf):
        row, rej = reject_one(cfg, cnf)
        with lock:
            runs[row["instance"]] = row
            rejs[rej["instance"]] = rej
            write_rows(os.path.join(cfg.run_dir, "runs.csv"), runs)
            write_reject_rows(rej_path, rejs)

    with ThreadPoolExecutor(max_workers=cfg.parallel) as ex:
        for fut in [ex.submit(job, p) for p in todo]:
            fut.result()
    ok = 0
    for p in files:
        r = rejs[os.path.basename(p)]
        if reject_counts(r):
            ok += 1
        else:
            note(f"{r['instance']}: answer {r['answer']}, drat-trim -L {r['lrat']}, "
                 f"original {r['orig']}, altered {r['altered']} (removed ID {r['removed_id']})")
    word = "PASA" if ok == total else "FALLA"
    return verdict(f"{word} rechazo {ok}/{total}", EXIT_PASS if ok == total else EXIT_FAIL)


# ---------------------------------------------------------------- diff (C12)

DIFF_SEEDS = range(1, 1001)
DIFF_SOLVERS = ("certero", "kissat", "cadical")


def diff_instances():
    """(n, seed) of D13: n = 50 + 50·((s − 1) mod 4), s = 1..1000, k = 3."""
    return [(50 + 50 * ((s - 1) % 4), s) for s in DIFF_SEEDS]


def load_randcnf():
    spec = importlib.util.spec_from_file_location("randcnf",
                                                  os.path.join(ROOT, "tools", "randcnf.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def generate_diff_set():
    """Write work/instances/diff/r<n>-<s>.cnf (only files that changed) and drop stray files."""
    randcnf = load_randcnf()
    d = os.path.join(INSTANCES, "diff")
    os.makedirs(d, exist_ok=True)
    names = set()
    for n, s in diff_instances():
        name = f"r{n}-{s}.cnf"
        names.add(name)
        write_if_changed(os.path.join(d, name), randcnf.generate(n, 3, s))
    for name in os.listdir(d):
        if name not in names:
            os.remove(os.path.join(d, name))
    return sorted(os.path.join(d, n) for n in names)


def diff_disagreement(rows):
    """`rows` maps each solver of DIFF_SOLVERS to its row for one instance. Return None if they
    agree, otherwise the reason."""
    answers = {s: (rows[s]["answer"] if s in rows else "NONE") for s in DIFF_SOLVERS}
    shown = ", ".join(f"{s} {a}" for s, a in answers.items())
    if any(a not in ("SAT", "UNSAT") for a in answers.values()):
        return f"not every answer is SAT or UNSAT: {shown}"
    if len(set(answers.values())) > 1:
        return f"answers differ: {shown}"
    if not certified_answer(rows["certero"]):
        c = rows["certero"]
        return (f"certero {c['answer']} not certified (model_ok {c['model_ok']}, "
                f"verify_result {c['verify_result']})")
    return None


def count_disagreements(by_solver):
    """`by_solver` maps each solver to its list of rows; return [(instance, reason)] by name."""
    index = {s: {r["instance"]: r for r in rows} for s, rows in by_solver.items()}
    names = sorted(set().union(*(set(v) for v in index.values()))) if index else []
    out = []
    for name in names:
        reason = diff_disagreement({s: index[s][name] for s in index if name in index[s]})
        if reason is not None:
            out.append((name, reason))
    return out


def ensure_refs(names):
    todo = [n for n in names if not os.access(ref_binary(n), os.X_OK)]
    if not todo:
        return
    missing = missing_programs(["gcc", "g++", "make"])
    if missing:
        raise Missing("missing programs: " + " ".join(missing), EXIT_SYSTEM)
    for n in todo:
        err = build_one(n, pins.REFS[n], ref_binary(n))
        if err:
            raise Missing(err)


def cmd_diff(argv):
    try:
        ensure_certero()
        ensure_checkers(("drat-trim",))
        ensure_refs([s for s in DIFF_SOLVERS if s != "certero"])
    except Missing as e:
        note(str(e))
        return verdict("FALLA diferencial desacuerdos=0", e.code)
    files = generate_diff_set()
    time_limit, verify_limit = LIMITS["diff"]
    by_solver = {}
    for name in DIFF_SOLVERS:
        spec = (certero_spec(time_limit) if name == "certero"
                else reference_spec(name, ref_binary(name)))
        cfg = RunConfig(run="diff", solver=spec, time_limit=time_limit, verify_limit=verify_limit)
        by_solver[name] = run_set(cfg, files, lambda _name: "unknown")
    bad = count_disagreements(by_solver)
    for inst, reason in bad[:50]:
        note(f"{inst}: {reason}")
    if len(bad) > 50:
        note(f"... and {len(bad) - 50} more")
    if bad:
        return verdict(f"FALLA diferencial desacuerdos={len(bad)}", EXIT_FAIL)
    return verdict("PASA diferencial desacuerdos=0", EXIT_PASS)
