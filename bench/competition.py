"""Registration package (contract section 5.10): `description` (C25) and `published` (C27)."""
import importlib.util
import os
import re
import shutil
import subprocess

from bench.common import EXIT_FAIL, EXIT_PASS, EXIT_SYSTEM, ROOT, note, verdict

COMPETITION = os.path.join(ROOT, "competition")
DESCRIPTION = os.path.join(COMPETITION, "description.pdf")


def load_maker():
    """competition/make_description.py as a module (it is a script, not part of a package)."""
    path = os.path.join(COMPETITION, "make_description.py")
    spec = importlib.util.spec_from_file_location("make_description", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def normalize(text):
    return " ".join(text.split())


def missing_declarations(text, lines):
    """Declaration lines absent from the extracted text; whitespace (including the line breaks
    of a wrapped item) is normalized on both sides."""
    flat = normalize(text)
    return [line for line in lines if normalize(line) not in flat]


def page_count(pdfinfo_out):
    m = re.search(r"^Pages:\s+(\d+)\s*$", pdfinfo_out, re.M)
    return int(m.group(1)) if m else None


def cmd_description(argv):
    missing = [p for p in ("pdfinfo", "pdftotext") if shutil.which(p) is None]
    if missing:
        return verdict("FALLA descripcion faltan " + " ".join(missing), EXIT_SYSTEM)
    maker = load_maker()
    try:
        data = maker.build(ROOT)
    except (OSError, ValueError, KeyError) as e:
        return verdict(f"FALLA descripcion {e}", EXIT_FAIL)
    with open(DESCRIPTION + ".tmp", "wb") as f:
        f.write(data)
    os.replace(DESCRIPTION + ".tmp", DESCRIPTION)
    note(f"wrote {os.path.relpath(DESCRIPTION, ROOT)} ({len(data)} bytes)")

    info = subprocess.run(["pdfinfo", DESCRIPTION], capture_output=True, text=True)
    pages = page_count(info.stdout) if info.returncode == 0 else None
    if pages is None:
        return verdict("FALLA descripcion pdfinfo no la lee", EXIT_FAIL)
    note(f"pages: {pages}")
    if not 1 <= pages <= 2:
        return verdict(f"FALLA descripcion paginas={pages}", EXIT_FAIL)

    # -raw keeps the order of the content stream, which is the reading order of the columns.
    txt = subprocess.run(["pdftotext", "-raw", DESCRIPTION, "-"], capture_output=True,
                         text=True, encoding="utf-8", errors="replace")
    if txt.returncode != 0:
        return verdict("FALLA descripcion pdftotext no la lee", EXIT_FAIL)
    version = maker.read_version(os.path.join(ROOT, "Makefile"))
    lines = maker.count_lines(os.path.join(ROOT, "src"))
    absent = missing_declarations(txt.stdout, maker.declaration_lines(version, lines))
    for line in absent:
        note(f"missing: {line}")
    if absent:
        return verdict(f"FALLA descripcion declaracion faltan={len(absent)}", EXIT_FAIL)
    return verdict("PASA descripcion", EXIT_PASS)


def _git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True)


def cmd_published(argv):
    if shutil.which("git") is None:
        return verdict("FALLA push falta git", EXIT_SYSTEM)
    status = _git("status", "--porcelain")
    if status.returncode != 0:
        return verdict("FALLA push git status", EXIT_FAIL)
    if status.stdout.strip():
        note(status.stdout.rstrip())
        return verdict("FALLA push arbol sucio", EXIT_FAIL)
    branch = _git("rev-parse", "--abbrev-ref", "HEAD").stdout.strip()
    if not branch or branch == "HEAD":
        return verdict("FALLA push sin rama", EXIT_FAIL)
    ref = f"refs/remotes/origin/{branch}"
    if _git("rev-parse", "--verify", "--quiet", ref).returncode != 0:
        return verdict("FALLA push sin remoto", EXIT_FAIL)
    ahead = _git("log", "--oneline", f"origin/{branch}..HEAD")
    if ahead.returncode != 0:
        return verdict("FALLA push git log", EXIT_FAIL)
    if ahead.stdout.strip():
        note(ahead.stdout.rstrip())
        n = len(ahead.stdout.strip().splitlines())
        return verdict(f"FALLA push sin publicar={n}", EXIT_FAIL)
    return verdict("PASA push", EXIT_PASS)
