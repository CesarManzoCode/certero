"""Main 2025 measurement and its criteria (vault/CONTRACT.md §5.1, §5.2, §5.4, §5.5, §5.7).

- instances (C15): work/instances/main/ holds exactly the 60 files of annex A and the GBD hash of
  each one is its name (missing or wrong files are fetched again).
- measure (C16): prepares every binary and instance with network, then runs itself again inside
  `unshare --user --map-current-user --net` (77 if unshare fails). Inside, it refuses to measure
  if /proc/net/dev lists any interface other than `lo`, writes work/runs/main/conditions.json and
  runs the five solvers over the 60 instances: instances by name, the five solvers on one
  instance before the next, in the order certero, minisat, glucose, cadical, kissat, 3 slots,
  600 s, 3000 s of verification, 4 GiB. Before each run it checks that work/ has 50 GiB free.
  Rows already in work/runs/main/<solver>/runs.csv with the same binary and limits are kept.
- main-correct (C17), main-cert (C18), crashes (C19), vs-minisat (C21), proof-columns (C22),
  memory (C23) and conditions (C24) only read the rows; they never start a measurement.
"""
import argparse
import datetime
import json
import os
import shutil
import signal
import subprocess
import sys
import threading
from concurrent.futures import ThreadPoolExecutor

from bench import pins
from bench.build import ref_binary
from bench.certify import Missing, ensure_certero, ensure_checkers
from bench.common import (EXIT_FAIL, EXIT_PASS, EXIT_SYSTEM, INSTANCES, ROOT, WORK, note,
                          verdict)
from bench.criteria import ensure_refs
from bench.fetch import fetch_main_instance
from bench.runner import (LIMITS, MEMORY_LIMIT_BYTES, PARALLEL_RUNS, RUNS, RunConfig,
                          certero_spec, prepare_dir, read_rows, reference_spec, run_one,
                          write_rows)
from bench.scoring import (MAIN_EXPECTED, MAIN_NAMES, MAIN_SOLVERS, expected_of, par2,
                           read_combined_csv, solved_count)

MAIN_DIR = os.path.join(INSTANCES, "main")
RUN_DIR = os.path.join(RUNS, "main")
CONDITIONS = os.path.join(RUN_DIR, "conditions.json")

PROOF_MAX_BYTES = 42949672960            # 40 GiB (§5.5)
MIN_FREE_BYTES = 50 << 30                # 50 GiB free on the disk of work/ (§5.5)
MACHINE_MEMORY_BYTES = 14 << 30
SYSTEM_RESERVE_BYTES = 2 << 30

UNSHARE = ("unshare", "--user", "--map-current-user", "--net")
ISOLATION = " ".join(UNSHARE)
ISOLATED_ENV = "CERTERO_BENCH_NETNS"     # set in the re-executed child

CONDITION_KEYS = ("cpu_model", "kernel", "governor", "boost", "compiler", "network_interfaces",
                  "isolation", "memory_limit_bytes", "time_limit_s", "verify_limit_s",
                  "parallel_runs", "started", "finished")

# Runs whose certero rows the crashes criterion reads (C19).
CRASH_RUNS = ("uf20", "uf50", "uuf50", "uf100", "uuf100", "uf250", "uuf250", "dimacs", "main")


# ---------------------------------------------------------------- instances (C15)

def check_instances():
    """Fetch and check every annex A file; return (files that check, list of errors)."""
    ok, errors = 0, []
    for h in sorted(MAIN_EXPECTED):
        err = fetch_main_instance(h)
        if err:
            errors.append(err)
        else:
            ok += 1
    try:
        extra = sorted(n for n in os.listdir(MAIN_DIR)
                       if n.endswith(".cnf") and n not in MAIN_NAMES)
    except OSError:
        extra = []
    for n in extra:
        errors.append(f"{n} is not in annex A")
    return ok, errors


def cmd_instances(argv):
    ok, errors = check_instances()
    total = len(MAIN_NAMES)
    for e in errors:
        note(e)
    if errors or ok != total:
        return verdict(f"FALLA instancias {ok}/{total}", EXIT_FAIL)
    return verdict(f"PASA instancias {ok}/{total}", EXIT_PASS)


# ---------------------------------------------------------------- conditions

def parse_net_dev(text):
    """Interface names of a /proc/net/dev text (two header lines, then `name: counters`)."""
    names = []
    for line in text.splitlines()[2:]:
        if ":" in line:
            name = line.split(":", 1)[0].strip()
            if name:
                names.append(name)
    return names


def read_interfaces(path="/proc/net/dev"):
    with open(path) as f:
        return parse_net_dev(f.read())


def _read_first(path):
    try:
        with open(path) as f:
            return f.readline().strip()
    except OSError:
        return "unavailable"


def cpu_model(path="/proc/cpuinfo"):
    try:
        with open(path) as f:
            for line in f:
                if line.startswith("model name"):
                    return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return "unavailable"


def compiler_version():
    try:
        p = subprocess.run(["gcc", "--version"], stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    except OSError:
        return "unavailable"
    lines = p.stdout.splitlines()
    return lines[0].strip() if p.returncode == 0 and lines else "unavailable"


def machine_facts():
    """What the machine says now: the keys of conditions.json that do not come from the bench."""
    return {
        "cpu_model": cpu_model(),
        "kernel": os.uname().release,
        "governor": _read_first("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"),
        "boost": _read_first("/sys/devices/system/cpu/cpufreq/boost"),
        "compiler": compiler_version(),
    }


def contract_limits():
    time_limit, verify_limit = LIMITS["main"]
    return {"memory_limit_bytes": MEMORY_LIMIT_BYTES, "time_limit_s": time_limit,
            "verify_limit_s": verify_limit, "parallel_runs": PARALLEL_RUNS}


def utc_now():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def conditions_record(facts, interfaces, started, finished=None):
    """conditions.json of §5.2, with every key of CONDITION_KEYS."""
    rec = dict(facts)
    rec.update(contract_limits())
    rec.update(network_interfaces=list(interfaces), isolation=ISOLATION, started=started,
               finished=finished)
    return {k: rec[k] for k in CONDITION_KEYS}


def write_conditions(rec, path=CONDITIONS):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".part", "w") as f:
        json.dump(rec, f, indent=2, sort_keys=True)
        f.write("\n")
    os.replace(path + ".part", path)


def check_conditions(cond, facts):
    """Problems of a conditions.json against the machine now and the contract limits."""
    problems = [f"missing key {k}" for k in CONDITION_KEYS if k not in cond]
    for k in ("cpu_model", "kernel", "governor", "compiler"):
        if k in cond and cond[k] != facts[k]:
            problems.append(f"{k}: recorded {cond[k]!r}, machine {facts[k]!r}")
    for k, v in contract_limits().items():
        if k in cond and cond[k] != v:
            problems.append(f"{k}: recorded {cond[k]!r}, contract {v!r}")
    if "network_interfaces" in cond and cond["network_interfaces"] != ["lo"]:
        problems.append(f"network_interfaces: {cond['network_interfaces']!r}, expected ['lo']")
    if "isolation" in cond and cond["isolation"] != ISOLATION:
        problems.append(f"isolation: {cond['isolation']!r}, expected {ISOLATION!r}")
    for k in ("started", "finished"):
        if k in cond and not (isinstance(cond[k], str) and cond[k]):
            problems.append(f"{k} is empty")
    return problems


def cmd_conditions(argv):
    try:
        with open(CONDITIONS) as f:
            cond = json.load(f)
    except (OSError, ValueError) as e:
        note(f"cannot read {CONDITIONS}: {e}")
        return verdict("FALLA condiciones", EXIT_FAIL)
    problems = check_conditions(cond, machine_facts())
    for p in problems:
        note(p)
    if problems:
        return verdict("FALLA condiciones", EXIT_FAIL)
    return verdict("PASA condiciones", EXIT_PASS)


# ---------------------------------------------------------------- measure (C16)

def main_configs():
    time_limit, verify_limit = LIMITS["main"]
    cfgs = {}
    for name in MAIN_SOLVERS:
        spec = (certero_spec(time_limit, (f"--proof-max-bytes={PROOF_MAX_BYTES}",))
                if name == "certero" else reference_spec(name, ref_binary(name)))
        cfgs[name] = RunConfig(run="main", solver=spec, time_limit=time_limit,
                               verify_limit=verify_limit)
    return cfgs


def disk_free(path=WORK):
    return shutil.disk_usage(path).free


def measure_main(cfgs, files, free_bytes=disk_free, run=run_one):
    """Run every (instance, solver) pair still missing, in the order of §5.4, on cfg.parallel
    slots. Return ({solver: {instance: row}}, free bytes seen when the disk was too full or None).
    A pair whose free-disk check fails is not started, nor is any pair after it."""
    rows = {name: prepare_dir(cfg) for name, cfg in cfgs.items()}
    order = [name for name in MAIN_SOLVERS if name in cfgs]
    todo = [(cnf, name) for cnf in sorted(files, key=os.path.basename) for name in order
            if os.path.basename(cnf) not in rows[name]]
    locks = {name: threading.Lock() for name in order}
    stop = threading.Event()
    low = []

    def job(cnf, name):
        if stop.is_set():
            return
        free = free_bytes()
        if free < MIN_FREE_BYTES:
            low.append(free)
            stop.set()
            return
        row = run(cfgs[name], cnf, expected_of(os.path.basename(cnf)))
        with locks[name]:
            rows[name][row["instance"]] = row
            write_rows(os.path.join(cfgs[name].run_dir, "runs.csv"), rows[name])

    parallel = max(cfg.parallel for cfg in cfgs.values())
    with ThreadPoolExecutor(max_workers=parallel) as ex:
        for fut in [ex.submit(job, cnf, name) for cnf, name in todo]:
            fut.result()
    for name in order:
        write_rows(os.path.join(cfgs[name].run_dir, "runs.csv"), rows[name])
    return rows, (min(low) if low else None)


def prepare_measure():
    """Everything that needs the network or a build, done before entering the namespace."""
    ensure_certero()
    ensure_checkers(("drat-trim",))
    ensure_refs([s for s in MAIN_SOLVERS if s != "certero"])
    ok, errors = check_instances()
    for e in errors:
        note(e)
    if errors or ok != len(MAIN_NAMES):
        raise Missing(f"main instances {ok}/{len(MAIN_NAMES)}")


def measure_isolated(argv):
    """Body of `measure` inside the network namespace."""
    interfaces = read_interfaces()
    if interfaces != ["lo"]:
        note(f"network interfaces {interfaces}: refusing to measure outside an empty namespace")
        return verdict("FALLA medicion", EXIT_FAIL)
    facts = machine_facts()
    started = utc_now()
    try:
        with open(CONDITIONS) as f:
            old = json.load(f)
        # An interrupted measurement on the same machine keeps its start.
        if (not old.get("finished") and old.get("started")
                and all(old.get(k) == v for k, v in facts.items())):
            started = old["started"]
    except (OSError, ValueError, AttributeError):
        pass
    write_conditions(conditions_record(facts, interfaces, started))
    files = [os.path.join(MAIN_DIR, n) for n in MAIN_NAMES]
    rows, low = measure_main(main_configs(), files)
    if low is not None:
        note(f"{low / (1 << 30):.1f} GiB free on the disk of work/, need 50 GiB")
        return verdict("FALLA disco", EXIT_FAIL)
    missing = [(s, n) for s in MAIN_SOLVERS for n in MAIN_NAMES if n not in rows[s]]
    for s, n in missing[:10]:
        note(f"{s}: no row for {n}")
    if missing:
        return verdict("FALLA medicion", EXIT_FAIL)
    write_conditions(conditions_record(facts, interfaces, started, utc_now()))
    return verdict("PASA medicion", EXIT_PASS)


def cmd_measure(argv):
    if os.environ.get(ISOLATED_ENV) == "1":
        return measure_isolated(argv)
    try:
        prepare_measure()
    except Missing as e:
        note(str(e))
        return verdict("FALLA medicion", e.code)
    if shutil.which(UNSHARE[0]) is None:
        note("unshare not found")
        return verdict("FALLA medicion", EXIT_SYSTEM)
    probe = subprocess.run([*UNSHARE, "true"], stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if probe.returncode != 0:
        note(f"{ISOLATION} failed ({probe.returncode}): {probe.stdout.strip()}")
        return verdict("FALLA medicion", EXIT_SYSTEM)
    sys.stdout.flush()
    env = dict(os.environ, **{ISOLATED_ENV: "1"})
    rc = subprocess.run([*UNSHARE, sys.executable, "-m", "bench", "measure", *argv],
                        cwd=ROOT, env=env).returncode
    if rc in (EXIT_PASS, EXIT_FAIL, EXIT_SYSTEM):
        return rc
    # The child died before printing its verdict.
    return verdict("FALLA medicion", EXIT_FAIL)


# ---------------------------------------------------------------- reading the rows

def csv_arg(argv, prog):
    p = argparse.ArgumentParser(prog=f"python3 -m bench {prog}")
    p.add_argument("--csv", help="CSV with the format of results/main2025.csv")
    return p.parse_args(argv).csv


def load_main(csv_path=None):
    """{solver: {instance: row}} from work/runs/main/<solver>/runs.csv or from a combined CSV."""
    if csv_path:
        return read_combined_csv(csv_path)
    return {s: read_rows(os.path.join(RUN_DIR, s, "runs.csv")) for s in MAIN_SOLVERS}


def missing_rows(by_solver, solvers):
    return [(s, n) for s in solvers for n in MAIN_NAMES if n not in by_solver.get(s, {})]


def report_missing(missing, limit=10):
    for s, n in missing[:limit]:
        note(f"{s}: no row for {n}")
    if len(missing) > limit:
        note(f"... and {len(missing) - limit} more")


# ---------------------------------------------------------------- main-correct (C17)

def main_incorrect(by_solver):
    """[(instance, reason)] for each SAT/UNSAT answer of certero that contradicts the `result` of
    annex A or the SAT/UNSAT answer of a reference on the same instance."""
    out = []
    certero = by_solver.get("certero", {})
    for inst in sorted(certero):
        answer = certero[inst]["answer"]
        if answer not in ("SAT", "UNSAT"):
            continue
        reasons = []
        exp = expected_of(inst)
        if exp in ("sat", "unsat") and answer.lower() != exp:
            reasons.append(f"GBD {exp}")
        for ref in MAIN_SOLVERS[1:]:
            r = by_solver.get(ref, {}).get(inst)
            if r is not None and r["answer"] in ("SAT", "UNSAT") and r["answer"] != answer:
                reasons.append(f"{ref} {r['answer']}")
        if reasons:
            out.append((inst, f"certero {answer} contradicts " + ", ".join(reasons)))
    return out


def cmd_main_correct(argv):
    by_solver = load_main()
    missing = missing_rows(by_solver, ("certero",))
    report_missing(missing)
    bad = main_incorrect(by_solver)
    for inst, reason in bad:
        note(f"{inst}: {reason}")
    if bad or missing:
        return verdict(f"FALLA main incorrectas={len(bad)}", EXIT_FAIL)
    return verdict("PASA main incorrectas=0", EXIT_PASS)


# ---------------------------------------------------------------- main-cert (C18)

def main_cert(certero_rows):
    """(solved count of §5.7, problems). A rejected proof or a wrong model is a problem; a
    verification that ran out of time or memory only leaves the instance unsolved."""
    problems = []
    for inst in sorted(certero_rows):
        r = certero_rows[inst]
        if r["answer"] == "UNSAT" and r["verify_result"] == "REJECTED":
            problems.append((inst, "proof REJECTED by drat-trim"))
        if r["answer"] == "SAT" and r["model_ok"] != "1":
            problems.append((inst, f"model_ok {r['model_ok']}"))
    return solved_count(certero_rows), problems


def cmd_main_cert(argv):
    certero = load_main()["certero"]
    missing = missing_rows({"certero": certero}, ("certero",))
    report_missing(missing)
    n, problems = main_cert(certero)
    for inst, reason in problems:
        note(f"{inst}: {reason}")
    if problems or missing:
        return verdict(f"FALLA main certificadas={n}", EXIT_FAIL)
    return verdict(f"PASA main certificadas={n}", EXIT_PASS)


# ---------------------------------------------------------------- crashes (C19)

def is_crash(row):
    """A signal is a crash unless it is the bench's own kill (SIGTERM or SIGKILL, time_limit_hit 1)."""
    try:
        sig = int(row["signal"])
    except (KeyError, ValueError):
        return True
    if sig == 0:
        return False
    return not (sig in (signal.SIGTERM, signal.SIGKILL) and row["time_limit_hit"] == "1")


def count_crashes(rows_by_run):
    """`rows_by_run` maps a run to its certero rows {instance: row}; return [(run, instance, sig)]."""
    return [(run, inst, rows[inst]["signal"]) for run, rows in rows_by_run.items()
            for inst in sorted(rows) if is_crash(rows[inst])]


def cmd_crashes(argv):
    rows_by_run = {run: read_rows(os.path.join(RUNS, run, "certero", "runs.csv"))
                   for run in CRASH_RUNS}
    absent = [run for run, rows in rows_by_run.items() if not rows]
    for run in absent:
        note(f"work/runs/{run}/certero/runs.csv is missing or empty")
    crashes = count_crashes(rows_by_run)
    for run, inst, sig in crashes:
        note(f"{run}/{inst}: signal {sig}")
    if crashes or absent:
        return verdict(f"FALLA caidas={len(crashes)}", EXIT_FAIL)
    return verdict("PASA caidas=0", EXIT_PASS)


# ---------------------------------------------------------------- vs-minisat (C21)

def cmd_vs_minisat(argv):
    by_solver = load_main(csv_arg(argv, "vs-minisat"))
    missing = missing_rows(by_solver, ("certero", "minisat"))
    report_missing(missing)
    c = solved_count(by_solver.get("certero", {}))
    m = solved_count(by_solver.get("minisat", {}))
    note(f"solved: certero {c} (PAR-2 {par2(by_solver.get('certero', {})):.1f}), "
         f"minisat {m} (PAR-2 {par2(by_solver.get('minisat', {})):.1f})")
    if missing or c < m:
        return verdict("FALLA certero>=minisat", EXIT_FAIL)
    return verdict("PASA certero>=minisat", EXIT_PASS)


# ---------------------------------------------------------------- proof-columns (C22)

VERIFY_RESULTS = ("VERIFIED", "REJECTED", "TIMEOUT", "MEMOUT", "ERROR")


def _is_hex64(s):
    return len(s) == 64 and all(c in "0123456789abcdef" for c in s)


def _is_number(s):
    try:
        float(s)
        return True
    except ValueError:
        return False


def proof_column_problems(certero_rows):
    """Every certero row that ran (answer other than NONE) has proof_bytes and proof_sha256; an
    UNSAT row also has its drat-trim verification columns; any other row has none."""
    out = []
    for inst in sorted(certero_rows):
        r = certero_rows[inst]
        if r["answer"] != "NONE":
            if not r["proof_bytes"].isdigit() or not _is_hex64(r["proof_sha256"]):
                out.append((inst, f"proof_bytes {r['proof_bytes']!r}, "
                                  f"proof_sha256 {r['proof_sha256']!r}"))
        if r["answer"] == "UNSAT":
            if (r["verifier"] != "drat-trim" or r["verify_result"] not in VERIFY_RESULTS
                    or not _is_number(r["verify_wall_s"])
                    or not r["verify_maxrss_kib"].isdigit()):
                out.append((inst, f"verifier {r['verifier']!r}, verify_result "
                                  f"{r['verify_result']!r}, verify_wall_s {r['verify_wall_s']!r}, "
                                  f"verify_maxrss_kib {r['verify_maxrss_kib']!r}"))
        elif r["verifier"] != "none" or r["verify_result"] != "NA":
            out.append((inst, f"answer {r['answer']} with verifier {r['verifier']!r} and "
                              f"verify_result {r['verify_result']!r}"))
    return out


def cmd_proof_columns(argv):
    by_solver = load_main(csv_arg(argv, "proof-columns"))
    certero = by_solver.get("certero", {})
    missing = missing_rows(by_solver, ("certero",))
    report_missing(missing)
    problems = proof_column_problems(certero)
    for inst, reason in problems[:20]:
        note(f"{inst}: {reason}")
    if problems or missing:
        return verdict("FALLA columnas-prueba", EXIT_FAIL)
    return verdict("PASA columnas-prueba", EXIT_PASS)


# ---------------------------------------------------------------- memory (C23)

MEMORY_LIMIT_KIB = MEMORY_LIMIT_BYTES // 1024


def declared_memory_ok(limit=MEMORY_LIMIT_BYTES, parallel=PARALLEL_RUNS):
    return limit * parallel <= MACHINE_MEMORY_BYTES - SYSTEM_RESERVE_BYTES


def memory_problems(certero_rows, limit_kib=MEMORY_LIMIT_KIB):
    """[(instance, reason)] for each maxrss_kib or verify_maxrss_kib above the limit (or unreadable)."""
    out = []
    for inst in sorted(certero_rows):
        r = certero_rows[inst]
        for col in ("maxrss_kib", "verify_maxrss_kib"):
            v = r[col]
            if v == "":
                continue
            if not v.isdigit():
                out.append((inst, f"{col} {v!r}"))
            elif int(v) > limit_kib:
                out.append((inst, f"{col} {v} > {limit_kib}"))
    return out


def cmd_memory(argv):
    by_solver = load_main(csv_arg(argv, "memory"))
    problems = []
    if not declared_memory_ok():
        problems.append(("declared", f"{MEMORY_LIMIT_BYTES} B x {PARALLEL_RUNS} > "
                                     f"{MACHINE_MEMORY_BYTES - SYSTEM_RESERVE_BYTES} B"))
    missing = missing_rows(by_solver, ("certero",))
    report_missing(missing)
    problems += [(f"main/{i}", r) for i, r in memory_problems(by_solver.get("certero", {}))]
    newbench = read_rows(os.path.join(RUNS, "newbench", "certero", "runs.csv"))
    if newbench:
        problems += [(f"newbench/{i}", r) for i, r in memory_problems(newbench)]
    else:
        note("work/runs/newbench/certero/runs.csv not measured yet; only main is checked")
    for where, reason in problems:
        note(f"{where}: {reason}")
    if problems or missing:
        return verdict("FALLA memoria", EXIT_FAIL)
    return verdict("PASA memoria", EXIT_PASS)
