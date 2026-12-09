"""Publication of the Main 2025 measurement and its report (vault/CONTRACT.md §5.7, §5.8).

- publish: results/main2025.csv is the concatenation, with one header, of the runs.csv files of
  work/runs/main/<solver>/ in the order certero, minisat, glucose, cadical, kissat and, inside each
  solver, by `instance`; rows are copied byte for byte. results/conditions.json is a copy of
  work/runs/main/conditions.json.
- report (C20): writes results/REPORT.md from those two files, deterministically (no generation
  date). The per-solver table is written with bench/scoring.py. Then the numbers of the table are
  read back from the written file and compared with a second count made here from the raw CSV
  lines (own parsing, own §5.7 rules, PAR-2 in integer milliseconds), so a slip in either path or
  a hand edit of the file shows up as `FALLA informe`. `report --check` only does the comparison.
"""
import argparse
import decimal
import json
import os
import shutil

from bench import pins
from bench.common import EXIT_FAIL, EXIT_PASS, ROOT, note, verdict
from bench.runner import HEADER, LIMITS, RUNS
from bench.scoring import (MAIN_LIMIT_S, MAIN_NAMES, MAIN_SOLVERS, expected_of, is_solved, par2,
                           read_combined_csv)

RESULTS = os.path.join(ROOT, "results")
MAIN_RUNS = os.path.join(RUNS, "main")
CSV_NAME = "main2025.csv"
CONDITIONS_NAME = "conditions.json"
REPORT_NAME = "REPORT.md"

TABLE_HEADER = "| solver | sat | unsat | solved | par2 |"
TABLE_RULE = "| --- | --- | --- | --- | --- |"


def _write_atomic(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


# ---------------------------------------------------------------- publish

def combined_bytes(runs_dir):
    """Bytes of results/main2025.csv built from `runs_dir`/<solver>/runs.csv. Raise ValueError if
    a file is missing, has another header or holds a row of another solver."""
    header = HEADER.encode()
    out = [header + b"\n"]
    for solver in MAIN_SOLVERS:
        path = os.path.join(runs_dir, solver, "runs.csv")
        try:
            with open(path, "rb") as f:
                lines = f.read().splitlines(keepends=True)
        except OSError as e:
            raise ValueError(f"{path}: {e.strerror}") from None
        if not lines or lines[0].rstrip(b"\r\n") != header:
            raise ValueError(f"{path}: header is not the runs.csv header")
        rows = []
        for n, line in enumerate(lines[1:], start=2):
            if not line.strip():
                raise ValueError(f"{path}: line {n} is empty")
            fields = line.split(b",")
            if len(fields) < 2 or fields[1] != solver.encode():
                raise ValueError(f"{path}: line {n} is not a {solver} row")
            rows.append(line if line.endswith(b"\n") else line + b"\n")
        rows.sort(key=lambda line: line.split(b",", 1)[0])
        note(f"{solver}: {len(rows)} rows")
        out.extend(rows)
    return b"".join(out)


def publish(runs_dir, results_dir):
    """Write results/main2025.csv and results/conditions.json. Raise ValueError on bad input."""
    data = combined_bytes(runs_dir)
    conditions = os.path.join(runs_dir, CONDITIONS_NAME)
    if not os.path.isfile(conditions):
        raise ValueError(f"{conditions}: missing")
    _write_atomic(os.path.join(results_dir, CSV_NAME), data)
    os.makedirs(results_dir, exist_ok=True)
    shutil.copyfile(conditions, os.path.join(results_dir, CONDITIONS_NAME))


def cmd_publish(argv):
    ap = argparse.ArgumentParser(prog="python3 -m bench publish")
    ap.add_argument("--runs", default=MAIN_RUNS, help="directory of the Main runs")
    ap.add_argument("--results", default=RESULTS, help="directory of the published files")
    args = ap.parse_args(argv)
    try:
        publish(args.runs, args.results)
    except ValueError as e:
        note(str(e))
        return verdict("FALLA publicacion", EXIT_FAIL)
    return verdict("PASA publicacion", EXIT_PASS)


# ---------------------------------------------------------------- report

CONDITION_LABELS = (
    ("cpu_model", "Procesador"),
    ("kernel", "Kernel"),
    ("governor", "Gobernador de CPU"),
    ("boost", "Turbo"),
    ("compiler", "Compilador"),
    ("network_interfaces", "Interfaces de red durante la medición"),
    ("isolation", "Aislamiento"),
    ("memory_limit_bytes", "Límite de memoria por proceso (bytes)"),
    ("time_limit_s", "Límite del solucionador (s)"),
    ("verify_limit_s", "Límite de verificación (s)"),
    ("parallel_runs", "Corridas simultáneas"),
    ("started", "Inicio"),
    ("finished", "Fin"),
)


def _condition_value(value):
    if isinstance(value, list):
        return ", ".join(f"`{v}`" for v in value)
    return f"`{value}`"


def _answer_cell(row):
    """Answer and wall time of one row; an answer that does not count is marked."""
    if row is None:
        return "—"
    cell = f"{row['answer']} {row['wall_s']}"
    if row["answer"] in ("SAT", "UNSAT") and not is_solved(row):
        cell += " (no cuenta)"
    return cell


def _blank(value):
    return value if value else "—"


def solver_lines(by_solver):
    """Rows of the per-solver table, written with bench/scoring.py."""
    lines = []
    for solver in MAIN_SOLVERS:
        rows = by_solver.get(solver, {})
        solved = [r for r in rows.values() if is_solved(r)]
        sat = sum(1 for r in solved if r["answer"] == "SAT")
        unsat = sum(1 for r in solved if r["answer"] == "UNSAT")
        lines.append(f"| {solver} | {sat} | {unsat} | {len(solved)} | {par2(rows):.1f} |")
    return lines


def not_counted_lines(by_solver):
    """Answers that the table does not count, by reason."""
    lines = ["| solver | SAT con modelo rechazado | UNSAT sin verificar | "
             "respuesta contraria a GBD | fuera de los límites |",
             "| --- | --- | --- | --- | --- |"]
    for solver in MAIN_SOLVERS:
        bad_model = unverified = contrary = outside = 0
        for r in by_solver.get(solver, {}).values():
            if r["answer"] not in ("SAT", "UNSAT") or is_solved(r):
                continue
            if r["signal"] != "0" or r["time_limit_hit"] != "0" or \
                    float(r["wall_s"]) > MAIN_LIMIT_S:
                outside += 1
            elif r["answer"] == "SAT" and r["model_ok"] != "1":
                bad_model += 1
            elif solver == "certero":
                unverified += 1
            else:
                contrary += 1
        lines.append(f"| {solver} | {bad_model} | {unverified} | {contrary} | {outside} |")
    return lines


def render(by_solver, conditions):
    """Text of results/REPORT.md."""
    limit = MAIN_LIMIT_S
    out = [
        "# Informe de la medición del Main 2025",
        "",
        "Generado por `python3 -m bench report` desde `results/main2025.csv` y "
        "`results/conditions.json`; no se edita a mano.",
        "",
        "## Conclusión",
        "",
        "La conclusión permitida, declarada antes de medir, es **comparable**: certero y las "
        "referencias responden la misma pregunta con garantías distintas. certero escribe una "
        "prueba DRAT en cada corrida y su respuesta solo cuenta si queda certificada; MiniSat, "
        "Glucose, CaDiCaL y Kissat no generan prueba. La diferencia de tiempo es el costo de "
        "certificar, nunca un \"más rápido\" ni un \"más lento\". Solo se concluye sobre "
        "instancias resueltas y PAR-2, en esta máquina, este subconjunto de 60 instancias y "
        "estos límites. Los límites de la comparación están en "
        "[`LIMITATIONS.md`](../LIMITATIONS.md).",
        "",
        "## Resultados por solucionador",
        "",
        f"Resuelta: para certero, SAT con modelo aceptado o UNSAT con prueba verificada; para las "
        f"referencias, SAT con modelo aceptado o UNSAT, sin contradecir el resultado de GBD. "
        f"Siempre sin señal, sin corte por el límite y en {limit} s o menos. `sat` y `unsat` "
        f"cuentan las resueltas por respuesta; `par2` suma el tiempo de reloj de cada instancia "
        f"resuelta y {2 * limit} s por cada instancia no resuelta, sobre las {len(MAIN_NAMES)} "
        f"del subconjunto.",
        "",
        TABLE_HEADER,
        TABLE_RULE,
        *solver_lines(by_solver),
        "",
        "Respuestas SAT o UNSAT que la tabla no cuenta:",
        "",
        *not_counted_lines(by_solver),
        "",
        "## Condiciones de medición",
        "",
        "Se midió con el turbo y el gobernador de CPU del sistema, sin fijarlos; sus valores "
        "registrados están abajo.",
        "",
    ]
    for key, label in CONDITION_LABELS:
        value = conditions.get(key)
        out.append(f"- {label} (`{key}`): " + ("—" if value is None else _condition_value(value)))
    out += ["", "Binarios medidos (sha256 de la columna `solver_sha256`):", ""]
    for solver in MAIN_SOLVERS:
        hashes = sorted({r["solver_sha256"] for r in by_solver.get(solver, {}).values()})
        out.append(f"- {solver}: " + (", ".join(f"`{h}`" for h in hashes) if hashes else "—"))
    out += [
        "",
        "## Por instancia",
        "",
        "Cada celda de solucionador da la respuesta y el tiempo de reloj en segundos; "
        "\"(no cuenta)\" marca una respuesta SAT o UNSAT no resuelta según la definición de "
        "arriba. Para certero: tamaño de la prueba en bytes, tiempo de verificación en segundos y "
        "pico de memoria de la verificación en KiB.",
        "",
        "| instance | GBD | certero | prueba (bytes) | verificación (s) | verificación (KiB) | "
        "minisat | glucose | cadical | kissat |",
        "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |",
    ]
    names = sorted(set(MAIN_NAMES).union(*(rows.keys() for rows in by_solver.values())))
    for name in names:
        c = by_solver.get("certero", {}).get(name)
        cells = [name, expected_of(name), _answer_cell(c),
                 _blank(c["proof_bytes"]) if c else "—",
                 _blank(c["verify_wall_s"]) if c else "—",
                 _blank(c["verify_maxrss_kib"]) if c else "—"]
        cells += [_answer_cell(by_solver.get(s, {}).get(name)) for s in MAIN_SOLVERS[1:]]
        out.append("| " + " | ".join(cells) + " |")
    return "\n".join(out) + "\n"


# ---------------------------------------------------------------- independent recount

def recount(csv_path):
    """Second count of the per-solver table straight from the CSV lines, without bench/scoring.py:
    {solver: (sat, unsat, solved, par2_ms)} with PAR-2 in integer milliseconds. Raise ValueError
    on a malformed file."""
    limit_ms = LIMITS["main"][0] * 1000
    gbd = {h + ".cnf": result for h, result, _family, _size in pins.MAIN_INSTANCES}
    with open(csv_path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if not lines:
        raise ValueError(f"{csv_path}: empty")
    names = lines[0].split(",")
    at = {name: i for i, name in enumerate(names)}
    seen = {}
    for n, line in enumerate(lines[1:], start=2):
        fields = line.split(",")
        if len(fields) != len(names):
            raise ValueError(f"{csv_path}: line {n} has {len(fields)} fields")
        key = (fields[at["solver"]], fields[at["instance"]])
        if key in seen:
            raise ValueError(f"{csv_path}: line {n} repeats {key[0]} {key[1]}")
        seen[key] = fields
    out = {}
    for solver in MAIN_SOLVERS:
        sat = unsat = 0
        total_ms = 0
        for instance in sorted(gbd):
            fields = seen.get((solver, instance))
            ok = False
            if fields is not None:
                wall_ms = int(decimal.Decimal(fields[at["wall_s"]]) * 1000)
                answer = fields[at["answer"]]
                inside = (fields[at["signal"]] == "0" and fields[at["time_limit_hit"]] == "0"
                          and wall_ms <= limit_ms)
                if inside and answer == "SAT":
                    ok = fields[at["model_ok"]] == "1" and (
                        solver == "certero" or gbd[instance] != "unsat")
                elif inside and answer == "UNSAT":
                    ok = (fields[at["verify_result"]] == "VERIFIED" if solver == "certero"
                          else gbd[instance] != "sat")
                if ok:
                    sat += answer == "SAT"
                    unsat += answer == "UNSAT"
            total_ms += wall_ms if ok else 2 * limit_ms
        out[solver] = (sat, unsat, sat + unsat, total_ms)
    return out


def read_table(report_text):
    """Rows of the per-solver table of a REPORT.md: list of the five cells of each row."""
    lines = report_text.split("\n")
    if TABLE_HEADER not in lines:
        raise ValueError("REPORT.md: per-solver table not found")
    i = lines.index(TABLE_HEADER)
    if i + 1 >= len(lines) or lines[i + 1] != TABLE_RULE:
        raise ValueError("REPORT.md: per-solver table has no rule line")
    rows = []
    for line in lines[i + 2:]:
        if not line.startswith("|"):
            break
        rows.append([cell.strip() for cell in line.strip("|").split("|")])
    return rows


def _par2_matches(text, total_ms):
    """The one-decimal PAR-2 of the table is the exact sum rounded (either way on a tie)."""
    try:
        shown = decimal.Decimal(text)
    except decimal.InvalidOperation:
        return False
    if shown.as_tuple().exponent != -1:
        return False
    exact = decimal.Decimal(total_ms) / 1000
    q = decimal.Decimal("0.1")
    return shown in (exact.quantize(q, decimal.ROUND_HALF_UP),
                     exact.quantize(q, decimal.ROUND_HALF_DOWN))


def check_report(report_path, csv_path):
    """Compare the table of `report_path` with recount(csv_path). Return a list of problems."""
    with open(report_path, encoding="utf-8") as f:
        table = read_table(f.read())
    counts = recount(csv_path)
    problems = []
    if [row[0] if row else "" for row in table] != list(MAIN_SOLVERS):
        problems.append("solver rows are not " + ", ".join(MAIN_SOLVERS))
        return problems
    for row in table:
        if len(row) != 5:
            problems.append(f"{row[0]}: {len(row)} cells")
            continue
        sat, unsat, solved, total_ms = counts[row[0]]
        for label, cell, want in (("sat", row[1], sat), ("unsat", row[2], unsat),
                                  ("solved", row[3], solved)):
            if cell != str(want):
                problems.append(f"{row[0]}: {label} {cell} in the table, {want} recounted")
        if not _par2_matches(row[4], total_ms):
            problems.append(f"{row[0]}: par2 {row[4]} in the table, "
                            f"{decimal.Decimal(total_ms) / 1000} recounted")
    return problems


def write_report(results_dir):
    """Write results/REPORT.md from the published CSV and conditions."""
    by_solver = read_combined_csv(os.path.join(results_dir, CSV_NAME))
    with open(os.path.join(results_dir, CONDITIONS_NAME), encoding="utf-8") as f:
        conditions = json.load(f)
    _write_atomic(os.path.join(results_dir, REPORT_NAME), render(by_solver, conditions).encode())


def cmd_report(argv):
    ap = argparse.ArgumentParser(prog="python3 -m bench report")
    ap.add_argument("--results", default=RESULTS, help="directory of the published files")
    ap.add_argument("--check", action="store_true",
                    help="only compare the existing REPORT.md with the CSV")
    args = ap.parse_args(argv)
    report_path = os.path.join(args.results, REPORT_NAME)
    try:
        if not args.check:
            write_report(args.results)
            note(f"written {report_path}")
        problems = check_report(report_path, os.path.join(args.results, CSV_NAME))
    except (OSError, ValueError, decimal.InvalidOperation) as e:
        note(str(e))
        return verdict("FALLA informe", EXIT_FAIL)
    for p in problems:
        note(p)
    if problems:
        return verdict("FALLA informe", EXIT_FAIL)
    return verdict("PASA informe", EXIT_PASS)
