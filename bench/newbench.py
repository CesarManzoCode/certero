"""New benchmarks of the registration (vault/CONTRACT.md §5.4, §5.5, §5.9, D14, D26, annex E).

`python3 -m bench newbench` (C26):
- the 20 files competition/benchmarks/r340-<seed>.cnf of annex E exist and each GBD hash is the
  pinned one (bench/pins.py NEW_INSTANCES);
- none of those hashes is in the `features` table of work/dl/meta.db (`fetch` runs if it is
  missing);
- MiniSat runs with 60 s and certero with 3600 s and 3600 s of verification, in
  work/runs/newbench/<solver>/, 3 slots, 4 GiB; certero gets --proof-max-bytes of 40 GiB and no
  run starts with less than 50 GiB free on the disk of work/. Rows already measured with the same
  binary and limits are kept;
- an instance is interesting when MiniSat does not finish in 60 s and certero gives a certified
  answer (SAT with model_ok 1 or UNSAT with verify_result VERIFIED) in 3600 s or less.
"""
import os
import sqlite3
import threading
from concurrent.futures import ThreadPoolExecutor

from bench import pins
from bench.build import ref_binary
from bench.certify import Missing, ensure_certero, ensure_checkers
from bench.common import DL, EXIT_FAIL, EXIT_PASS, ROOT, note, verdict
from bench.criteria import ensure_refs
from bench.fetch import fetch_all
from bench.gbd import gbd_hash
from bench.mainrun import MIN_FREE_BYTES, PROOF_MAX_BYTES, disk_free
from bench.runner import (RunConfig, certero_spec, prepare_dir, reference_spec, run_one,
                          write_rows)
from bench.scoring import is_solved, within_limits

BENCH_DIR = os.path.join(ROOT, "competition", "benchmarks")
META_DB = os.path.join(DL, "meta.db")

RUN = "newbench"
MINISAT_LIMIT_S = 60
CERTERO_LIMIT_S = 3600
VERIFY_LIMIT_S = 3600
MIN_INTERESTING = 10

# Instance name -> (GBD hash, answer of annex E).
NEW_EXPECTED = {f"r340-{seed}.cnf": (h, answer) for seed, h, answer, _wall in pins.NEW_INSTANCES}
NEW_NAMES = tuple(sorted(NEW_EXPECTED))
SOLVERS = ("minisat", "certero")


# ---------------------------------------------------------------- files and hashes

def check_files(bench_dir=BENCH_DIR):
    """(files present with the pinned GBD hash, list of errors)."""
    ok, errors = 0, []
    for name in NEW_NAMES:
        path = os.path.join(bench_dir, name)
        if not os.path.exists(path):
            errors.append(f"{name}: missing")
            continue
        want = NEW_EXPECTED[name][0]
        try:
            got = gbd_hash(path)
        except ValueError as e:
            got = f"unparsable ({e})"
        if got != want:
            errors.append(f"{name}: GBD hash {got}, annex E {want}")
        else:
            ok += 1
    return ok, errors


def hashes_in_meta(db_path, hashes):
    """Sorted list of the `hashes` present in the `features` table of the SQLite file `db_path`."""
    hashes = sorted(set(hashes))
    con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        marks = ",".join("?" * len(hashes))
        found = con.execute(f"SELECT hash FROM features WHERE hash IN ({marks})", hashes)
        return sorted({r[0] for r in found})
    finally:
        con.close()


def ensure_meta_db(path=META_DB):
    if os.path.exists(path):
        return
    for e in fetch_all():
        note(e)
    if not os.path.exists(path):
        raise Missing(f"{path} is missing after fetch")


# ---------------------------------------------------------------- interesting instances

def minisat_finished(row):
    """MiniSat ended by itself with a SAT or UNSAT answer within 60 s."""
    return (row is not None and row.get("answer") in ("SAT", "UNSAT")
            and within_limits(row, MINISAT_LIMIT_S))


def certero_certified(row):
    """certero gave a certified answer (§5.7 rule) within 3600 s."""
    return row is not None and is_solved(row, CERTERO_LIMIT_S)


def interesting(minisat_rows, certero_rows, names=NEW_NAMES):
    """Names where MiniSat did not finish in 60 s and certero gave a certified answer. A missing
    certero row is not interesting; a missing MiniSat row is not either (nothing was measured)."""
    out = []
    for name in names:
        m, c = minisat_rows.get(name), certero_rows.get(name)
        if m is not None and not minisat_finished(m) and certero_certified(c):
            out.append(name)
    return out


def contradictions(certero_rows, expected=None):
    """[(name, reason)] for each certified certero answer that differs from annex E."""
    expected = expected or {n: a for n, (_h, a) in NEW_EXPECTED.items()}
    out = []
    for name in sorted(certero_rows):
        r = certero_rows[name]
        exp = expected.get(name)
        if certero_certified(r) and exp and r["answer"].lower() != exp:
            out.append((name, f"certero {r['answer']}, annex E {exp}"))
    return out


# ---------------------------------------------------------------- runs

def newbench_configs():
    return {
        "minisat": RunConfig(run=RUN, solver=reference_spec("minisat", ref_binary("minisat")),
                             time_limit=MINISAT_LIMIT_S, verify_limit=VERIFY_LIMIT_S),
        "certero": RunConfig(run=RUN, solver=certero_spec(
                                 CERTERO_LIMIT_S, (f"--proof-max-bytes={PROOF_MAX_BYTES}",)),
                             time_limit=CERTERO_LIMIT_S, verify_limit=VERIFY_LIMIT_S),
    }


def run_newbench(cfgs, files, free_bytes=disk_free, run=run_one):
    """Run every (solver, instance) pair still missing: all MiniSat runs first, then certero,
    instances by name, on cfg.parallel slots. Return ({solver: {instance: row}}, free bytes seen
    when the disk was too full or None); after a failed disk check nothing else starts."""
    rows = {name: prepare_dir(cfg) for name, cfg in cfgs.items()}
    order = [s for s in SOLVERS if s in cfgs]
    todo = [(name, cnf) for name in order for cnf in sorted(files, key=os.path.basename)
            if os.path.basename(cnf) not in rows[name]]
    locks = {name: threading.Lock() for name in order}
    stop = threading.Event()
    low = []

    def job(name, cnf):
        if stop.is_set():
            return
        free = free_bytes()
        if free < MIN_FREE_BYTES:
            low.append(free)
            stop.set()
            return
        inst = os.path.basename(cnf)
        row = run(cfgs[name], cnf, NEW_EXPECTED[inst][1] if inst in NEW_EXPECTED else "unknown")
        with locks[name]:
            rows[name][row["instance"]] = row
            write_rows(os.path.join(cfgs[name].run_dir, "runs.csv"), rows[name])

    parallel = max(cfg.parallel for cfg in cfgs.values())
    with ThreadPoolExecutor(max_workers=parallel) as ex:
        for fut in [ex.submit(job, name, cnf) for name, cnf in todo]:
            fut.result()
    for name in order:
        write_rows(os.path.join(cfgs[name].run_dir, "runs.csv"), rows[name])
    return rows, (min(low) if low else None)


# ---------------------------------------------------------------- newbench (C26)

def cmd_newbench(argv):
    ok, errors = check_files()
    for e in errors:
        note(e)
    try:
        ensure_meta_db()
        present = hashes_in_meta(META_DB, [h for h, _a in NEW_EXPECTED.values()])
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA benchmarks {ok} interesantes=0", e.code)
    except sqlite3.Error as e:
        note(f"cannot read {META_DB}: {e}")
        return verdict(f"FALLA benchmarks {ok} interesantes=0", EXIT_FAIL)
    for h in present:
        note(f"{h} is in meta.db")
    if errors or present:
        return verdict(f"FALLA benchmarks {max(0, ok - len(present))} interesantes=0", EXIT_FAIL)
    try:
        ensure_certero()
        ensure_checkers(("drat-trim",))
        ensure_refs(["minisat"])
    except Missing as e:
        note(str(e))
        return verdict(f"FALLA benchmarks {ok} interesantes=0", e.code)
    files = [os.path.join(BENCH_DIR, n) for n in NEW_NAMES]
    rows, low = run_newbench(newbench_configs(), files)
    found = interesting(rows["minisat"], rows["certero"])
    if low is not None:
        note(f"{low / (1 << 30):.1f} GiB free on the disk of work/, need 50 GiB")
        return verdict("FALLA disco", EXIT_FAIL)
    for name in NEW_NAMES:
        m, c = rows["minisat"].get(name), rows["certero"].get(name)
        note(f"{name}: minisat {m['answer'] + ' ' + m['wall_s'] if m else 'no row'}, "
             f"certero {c['answer'] + ' ' + c['wall_s'] if c else 'no row'}"
             f"{' interesting' if name in found else ''}")
    bad = contradictions(rows["certero"])
    for name, reason in bad:
        note(f"{name}: {reason}")
    missing = [(s, n) for s in SOLVERS for n in NEW_NAMES if n not in rows[s]]
    for s, n in missing:
        note(f"{s}: no row for {n}")
    if bad or missing or len(found) < MIN_INTERESTING:
        return verdict(f"FALLA benchmarks {ok} interesantes={len(found)}", EXIT_FAIL)
    return verdict(f"PASA benchmarks {ok} interesantes>={MIN_INTERESTING}", EXIT_PASS)
