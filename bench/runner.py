"""Measured runs of one solver over a list of instances (vault/CONTRACT.md §4, §5.2, §5.4, §5.5).

Every solver and verifier runs in its own session with RLIMIT_AS set in the child; the bench sends
SIGTERM to the session at the kill time and SIGKILL 5 s later, reaps the process with os.wait4
(CPU time and ru_maxrss) and measures wall time with the monotonic clock. At most `parallel`
slots run at once; the verification of an instance runs in the same slot, after its solver.

Layout of work/runs/<run>/<solver>/: per instance <stem>.out, <stem>.err, <stem>.vlog (if a
verifier ran) and, for MiniSat, <stem>.res; plus meta.json and runs.csv. A directory whose
meta.json matches the current solver sha256, limits and options keeps its rows; otherwise it is
emptied and every instance runs again.
"""
import csv
import hashlib
import io
import json
import os
import resource
import shutil
import signal
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field

from bench.common import ROOT, WORK, sha256_file

HEADER = ("instance,solver,solver_sha256,expected,answer,exit_code,signal,time_limit_hit,wall_s,"
          "cpu_s,maxrss_kib,proof_bytes,proof_sha256,verifier,verify_result,verify_wall_s,"
          "verify_maxrss_kib,model_ok")
COLUMNS = tuple(HEADER.split(","))

MEMORY_LIMIT_BYTES = 4 << 30
PARALLEL_RUNS = 3
KILL_GRACE_S = 5

# (solver limit, verification limit) in seconds per run (§5.4).
LIMITS = {name: (60, 600) for name in ("uf20", "uf50", "uuf50", "uf100", "uuf100", "uf250", "uuf250",
                                       "uuf50-rep", "uuf50-cake", "reject", "diff")}
LIMITS["dimacs"] = (300, 3000)
LIMITS["main"] = (600, 3000)

RUNS = os.path.join(WORK, "runs")
PROOFS = os.path.join(WORK, "proofs")
CERTERO = os.path.join(ROOT, "build", "certero")
MODELCHECK = os.path.join(ROOT, "tools", "modelcheck.py")
DRAT_TRIM = os.path.join(WORK, "tools", "drat-trim", "drat-trim")
CAKE_LPR = os.path.join(WORK, "tools", "cake_lpr", "cake_lpr")


@dataclass(frozen=True)
class SolverSpec:
    """How to invoke a solver. `style` is `certero` (INPUT PROOF), `minisat` (INPUT <stem>.res)
    or `stdout` (INPUT; `s` and `v` lines on stdout). `args` go before INPUT."""
    name: str
    binary: str
    style: str
    args: tuple = ()

    def argv(self, cnf, proof, res):
        if self.style == "certero":
            return [self.binary, *self.args, cnf, proof]
        if self.style == "minisat":
            return [self.binary, *self.args, cnf, res]
        return [self.binary, *self.args, cnf]


def certero_spec(time_limit, extra=(), binary=CERTERO):
    return SolverSpec("certero", binary, "certero", (f"--time-limit={time_limit}", *extra))


def reference_spec(name, binary):
    """Exact invocations of §5.4."""
    if name == "minisat":
        return SolverSpec(name, binary, "minisat", ("-verb=0",))
    args = {"glucose": ("-verb=0", "-model"), "cadical": ("-q",), "kissat": ("-q",)}[name]
    return SolverSpec(name, binary, "stdout", args)


@dataclass
class RunConfig:
    run: str
    solver: SolverSpec
    time_limit: int
    verify_limit: int
    verifier: str = "drat-trim"           # applied to UNSAT answers of certero: drat-trim, cake_lpr, none
    memory_limit: int = MEMORY_LIMIT_BYTES
    parallel: int = PARALLEL_RUNS
    runs_root: str = RUNS
    proofs_dir: str = PROOFS
    drat_trim: str = DRAT_TRIM
    cake_lpr: str = CAKE_LPR
    modelcheck: str = MODELCHECK
    _sha: dict = field(default_factory=dict, repr=False)

    @property
    def kill_after(self):
        """certero gets --time-limit and is killed 5 s later; references are killed at the limit."""
        return self.time_limit + KILL_GRACE_S if self.solver.style == "certero" else self.time_limit

    @property
    def run_dir(self):
        return os.path.join(self.runs_root, self.run, self.solver.name)

    @property
    def uses_verifier(self):
        return self.solver.style == "certero" and self.verifier != "none"

    @property
    def binary_proof(self):
        return "--proof-format=text" not in self.solver.args

    def sha(self, path):
        if path not in self._sha:
            self._sha[path] = sha256_file(path) if os.path.exists(path) else ""
        return self._sha[path]

    def meta(self):
        verifiers = {}
        if self.uses_verifier:
            verifiers["drat-trim"] = self.sha(self.drat_trim)
            if self.verifier == "cake_lpr":
                verifiers["cake_lpr"] = self.sha(self.cake_lpr)
        return {
            "run": self.run,
            "solver": self.solver.name,
            "solver_sha256": self.sha(self.solver.binary),
            "style": self.solver.style,
            "options": list(self.solver.args),
            "time_limit_s": self.time_limit,
            "kill_after_s": self.kill_after,
            "kill_grace_s": KILL_GRACE_S,
            "verify_limit_s": self.verify_limit,
            "memory_limit_bytes": self.memory_limit,
            "parallel_runs": self.parallel,
            "verifier": self.verifier if self.uses_verifier else "none",
            "verifier_sha256": verifiers,
            "modelcheck_sha256": self.sha(self.modelcheck),
        }


@dataclass
class Measure:
    exit_code: int
    signal: int
    time_limit_hit: int
    wall_s: float
    cpu_s: float
    maxrss_kib: int


def _limit_memory(limit):
    resource.setrlimit(resource.RLIMIT_AS, (limit, limit))


def _killpg(pgid, sig):
    try:
        os.killpg(pgid, sig)
    except (ProcessLookupError, PermissionError):
        pass


def measure(argv, stdout_path, stderr_path, kill_after, memory_limit=MEMORY_LIMIT_BYTES,
            grace=KILL_GRACE_S):
    """Run `argv` with its stdout in `stdout_path` and its stderr in `stderr_path` (or merged
    into stdout if None). The child gets RLIMIT_AS and its own session; at `kill_after` seconds
    the session gets SIGTERM and `grace` seconds later SIGKILL."""
    with open(stdout_path, "wb") as fo:
        fe = open(stderr_path, "wb") if stderr_path else None
        try:
            start = time.monotonic()
            try:
                proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=fo,
                                        stderr=fe if fe else subprocess.STDOUT,
                                        start_new_session=True,
                                        preexec_fn=lambda: _limit_memory(memory_limit))
            except OSError as e:
                (fe or fo).write(f"bench: cannot run {argv[0]}: {e}\n".encode())
                return Measure(127, 0, 0, time.monotonic() - start, 0.0, 0)
            done = threading.Event()
            hit = []

            def killer():
                if done.wait(kill_after):
                    return
                hit.append(1)
                _killpg(proc.pid, signal.SIGTERM)
                if not done.wait(grace):
                    _killpg(proc.pid, signal.SIGKILL)

            t = threading.Thread(target=killer, daemon=True)
            t.start()
            _, status, ru = os.wait4(proc.pid, 0)
            wall = time.monotonic() - start
            done.set()
            t.join()
            # Reap leftovers of the session (children of the solver), then tell Popen it is done.
            _killpg(proc.pid, signal.SIGKILL)
            proc.returncode = os.waitstatus_to_exitcode(status)
        finally:
            if fe:
                fe.close()
    sig = os.WTERMSIG(status) if os.WIFSIGNALED(status) else 0
    return Measure(proc.returncode, sig, 1 if hit else 0, wall, ru.ru_utime + ru.ru_stime,
                   ru.ru_maxrss)


def _lines(text):
    """Lines of a verifier output, with `\\r` treated as a line break and outer blanks removed."""
    return [ln.strip() for ln in text.replace("\r", "\n").split("\n")]


def classify_drat_trim(text, killed=False):
    """verify_result from a drat-trim output, by its `s` line and never by its exit code (§4)."""
    lines = _lines(text)
    if killed:
        return "TIMEOUT"
    if "s NOT VERIFIED" in lines:
        return "REJECTED"
    if "s VERIFIED" in lines:
        return "VERIFIED"
    if "s TIMEOUT" in lines:
        return "TIMEOUT"
    if any(ln.startswith("c MEMOUT") for ln in lines):
        return "MEMOUT"
    return "ERROR"


def classify_cake_lpr(stdout_text, exit_code=0, sig=0, killed=False):
    """cake_lpr accepts only with the exact stdout line `s VERIFIED UNSAT` (§4); it exits 0 also
    when it rejects, so a normal exit without that line is a rejection."""
    if "s VERIFIED UNSAT" in stdout_text.splitlines():
        return "VERIFIED"
    if killed:
        return "TIMEOUT"
    if sig == 0 and exit_code == 0:
        return "REJECTED"
    return "ERROR"


def read_text(path):
    try:
        with open(path, "rb") as f:
            return f.read().decode("utf-8", errors="replace")
    except OSError:
        return ""


def parse_answer(path, style):
    """`answer` column from a solver's raw output (.out, or .res for MiniSat)."""
    try:
        with open(path, "rb") as f:
            if style == "minisat":
                first = f.readline().strip()
                return {b"SAT": "SAT", b"UNSAT": "UNSAT", b"INDET": "UNKNOWN"}.get(first, "NONE")
            for raw in f:
                line = raw.rstrip(b"\r\n")
                if line.startswith(b"s "):
                    return {b"s SATISFIABLE": "SAT", b"s UNSATISFIABLE": "UNSAT",
                            b"s UNKNOWN": "UNKNOWN"}.get(line.rstrip(), "NONE")
    except OSError:
        pass
    return "NONE"


def check_model(cfg, cnf, output):
    try:
        p = subprocess.run([sys.executable, cfg.modelcheck, cnf, output], stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError:
        return "0"
    return "1" if p.returncode == 0 and p.stdout.strip() == b"MODEL OK" else "0"


def minisat_model_file(res, dest):
    """Rewrite MiniSat's `<stem>.res` (SAT, then the literals) as `v` lines for modelcheck."""
    with open(res, "rb") as f, open(dest, "wb") as out:
        f.readline()
        out.write(b"s SATISFIABLE\n")
        for raw in f:
            if raw.strip():
                out.write(b"v " + raw.strip() + b"\n")


def _remove(path):
    try:
        os.remove(path)
    except FileNotFoundError:
        pass


def proof_stats(path):
    h = hashlib.sha256()
    n = 0
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
            n += len(chunk)
    return n, h.hexdigest()


def verify_drat_trim(cfg, cnf, proof, vlog):
    argv = [cfg.drat_trim, cnf, proof, "-t", str(cfg.verify_limit), "-w"]
    if cfg.binary_proof:
        argv.append("-i")
    m = measure(argv, vlog, None, cfg.verify_limit + KILL_GRACE_S, cfg.memory_limit)
    return classify_drat_trim(read_text(vlog), m.time_limit_hit == 1), m.wall_s, m.maxrss_kib


def verify_cake(cfg, cnf, proof, vlog):
    """drat-trim -L to a temporary LRAT, then cake_lpr; the .vlog gets both raw outputs, the
    wall time is the sum and the memory the larger peak. The LRAT is deleted."""
    base = os.path.splitext(proof)[0]
    lrat = base + ".lrat"
    cake_out, cake_err = base + ".cake.out", base + ".cake.err"
    try:
        m1 = measure([cfg.drat_trim, cnf, proof, "-L", lrat], vlog, None, cfg.verify_limit,
                     cfg.memory_limit)
        result = classify_drat_trim(read_text(vlog), m1.time_limit_hit == 1)
        wall, rss = m1.wall_s, m1.maxrss_kib
        if result == "VERIFIED" and not os.path.exists(lrat):
            result = "ERROR"
        if result != "VERIFIED":
            return result, wall, rss
        left = max(1.0, cfg.verify_limit - m1.wall_s)
        m2 = measure([cfg.cake_lpr, "--CML_HEAP_SIZE=2048", "--CML_STACK_SIZE=512", cnf, lrat],
                     cake_out, cake_err, left, cfg.memory_limit)
        with open(vlog, "ab") as log:
            for part in (cake_out, cake_err):
                with open(part, "rb") as f:
                    shutil.copyfileobj(f, log)
        result = classify_cake_lpr(read_text(cake_out), m2.exit_code, m2.signal,
                                   m2.time_limit_hit == 1)
        return result, wall + m2.wall_s, max(rss, m2.maxrss_kib)
    finally:
        for p in (lrat, cake_out, cake_err):
            _remove(p)


def stem_of(instance):
    return instance[:-4] if instance.endswith(".cnf") else instance


def run_one(cfg, cnf, expected):
    """Solve one instance, certify its answer in the same slot and return its runs.csv row."""
    instance = os.path.basename(cnf)
    stem = stem_of(instance)
    d = cfg.run_dir
    out, err = os.path.join(d, stem + ".out"), os.path.join(d, stem + ".err")
    vlog, res = os.path.join(d, stem + ".vlog"), os.path.join(d, stem + ".res")
    for p in (vlog, res):
        _remove(p)
    proof = None
    if cfg.solver.style == "certero":
        os.makedirs(cfg.proofs_dir, exist_ok=True)
        proof = os.path.join(cfg.proofs_dir, f"{cfg.run}-{stem}.drat")
        _remove(proof)
    m = measure(cfg.solver.argv(cnf, proof, res), out, err, cfg.kill_after, cfg.memory_limit)
    answer = parse_answer(res if cfg.solver.style == "minisat" else out, cfg.solver.style)
    row = dict.fromkeys(COLUMNS, "")
    row.update(instance=instance, solver=cfg.solver.name, solver_sha256=cfg.sha(cfg.solver.binary),
               expected=expected, answer=answer, exit_code=str(m.exit_code), signal=str(m.signal),
               time_limit_hit=str(m.time_limit_hit), wall_s=f"{m.wall_s:.3f}",
               cpu_s=f"{m.cpu_s:.3f}", maxrss_kib=str(m.maxrss_kib), verifier="none",
               verify_result="NA", model_ok="NA")
    try:
        if proof and os.path.exists(proof):
            size, digest = proof_stats(proof)
            row.update(proof_bytes=str(size), proof_sha256=digest)
            if answer == "UNSAT" and cfg.uses_verifier:
                verify = verify_cake if cfg.verifier == "cake_lpr" else verify_drat_trim
                result, vwall, vrss = verify(cfg, cnf, proof, vlog)
                row.update(verifier=cfg.verifier, verify_result=result,
                           verify_wall_s=f"{vwall:.3f}", verify_maxrss_kib=str(vrss))
    finally:
        if proof:
            _remove(proof)
    if answer == "SAT":
        if cfg.solver.style == "minisat":
            model = os.path.join(cfg.proofs_dir, f"{cfg.run}-{cfg.solver.name}-{stem}.model")
            os.makedirs(cfg.proofs_dir, exist_ok=True)
            try:
                minisat_model_file(res, model)
                row["model_ok"] = check_model(cfg, cnf, model)
            finally:
                _remove(model)
        else:
            row["model_ok"] = check_model(cfg, cnf, out)
    return row


def read_rows(path):
    """Rows of a runs.csv keyed by instance; {} if missing or with a different header."""
    try:
        with open(path, newline="") as f:
            r = csv.reader(f)
            if tuple(next(r, ())) != COLUMNS:
                return {}
            return {row[0]: dict(zip(COLUMNS, row)) for row in r if len(row) == len(COLUMNS)}
    except OSError:
        return {}


def write_rows(path, rows):
    """Rewrite runs.csv atomically: exact header, one row per instance, sorted by instance."""
    buf = io.StringIO()
    buf.write(HEADER + "\n")
    w = csv.writer(buf, lineterminator="\n")
    for inst in sorted(rows):
        w.writerow([rows[inst][c] for c in COLUMNS])
    tmp = path + ".part"
    with open(tmp, "w", newline="") as f:
        f.write(buf.getvalue())
    os.replace(tmp, path)


def prepare_dir(cfg):
    """Return the reusable rows of the run directory, emptying it if meta.json changed."""
    d = cfg.run_dir
    meta = cfg.meta()
    meta_path = os.path.join(d, "meta.json")
    try:
        with open(meta_path) as f:
            old = json.load(f)
    except (OSError, ValueError):
        old = None
    if old == meta:
        return read_rows(os.path.join(d, "runs.csv"))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    with open(meta_path + ".part", "w") as f:
        json.dump(meta, f, indent=2, sort_keys=True)
        f.write("\n")
    os.replace(meta_path + ".part", meta_path)
    return {}


def run_set(cfg, instances, expected):
    """Run cfg.solver over `instances` (CNF paths) in name order and return their rows sorted by
    instance. `expected` maps an instance name to sat, unsat or unknown. Rows already in a
    matching run directory are reused; runs.csv is rewritten after every instance."""
    if not os.path.exists(cfg.solver.binary):
        raise FileNotFoundError(cfg.solver.binary)
    rows = prepare_dir(cfg)
    csv_path = os.path.join(cfg.run_dir, "runs.csv")
    by_name = {os.path.basename(p): p for p in instances}
    todo = [by_name[n] for n in sorted(by_name) if n not in rows]
    lock = threading.Lock()

    def job(cnf):
        row = run_one(cfg, cnf, expected(os.path.basename(cnf)))
        with lock:
            rows[row["instance"]] = row
            write_rows(csv_path, rows)

    with ThreadPoolExecutor(max_workers=cfg.parallel) as ex:
        for fut in [ex.submit(job, p) for p in todo]:
            fut.result()
    if not todo:
        write_rows(csv_path, rows)
    return [rows[n] for n in sorted(by_name)]
