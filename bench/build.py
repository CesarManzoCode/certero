"""`tools` and `refs` subcommands: build the pinned checkers and reference solvers from source.

Each source tarball (work/dl/refs/<name>.tar.gz, fetched if missing) is extracted to
work/build/<name>/, built with its pinned commands and the binary is copied to
work/tools/<name>/<name> (checkers) or work/refs/<name>/<name> (references). A stamp with the
tarball sha256 and the commands skips the build when nothing changed.
"""
import json
import os
import shutil
import tarfile

from bench import pins
from bench.common import (BUILD, EXIT_FAIL, EXIT_PASS, EXIT_SYSTEM, WORK, note, run_logged,
                          verdict)
from bench.fetch import fetch_source, source_path


def missing_programs(names):
    return [n for n in names if shutil.which(n) is None]


def build_one(name, pin, dest):
    """Build `name` and copy its binary to `dest`. Return None or the error message."""
    err = fetch_source(name)
    if err:
        return err
    stamp_path = os.path.join(BUILD, name + ".stamp")
    stamp = json.dumps({"sha256": pin["sha256"], "build": pin["build"], "binary": pin["binary"]},
                       sort_keys=True)
    if os.access(dest, os.X_OK) and os.path.exists(stamp_path):
        with open(stamp_path) as f:
            if f.read() == stamp:
                return None
    tree = os.path.join(BUILD, name)
    shutil.rmtree(tree, ignore_errors=True)
    os.makedirs(tree)
    if os.path.exists(stamp_path):
        os.remove(stamp_path)
    with tarfile.open(source_path(name), "r:gz") as t:
        t.extractall(tree, filter="data")
    tops = os.listdir(tree)
    if len(tops) != 1 or not os.path.isdir(os.path.join(tree, tops[0])):
        return f"{name}: tarball does not have a single top directory"
    src = os.path.join(tree, tops[0])
    log_path = os.path.join(BUILD, name + ".log")
    with open(log_path, "w") as log:
        for subdir, argv in pin["build"]:
            rc = run_logged(argv, os.path.join(src, subdir), log)
            if rc != 0:
                return f"{name}: `{' '.join(argv)}` exited {rc} (log {log_path})"
    binary = os.path.join(src, pin["binary"])
    if not os.access(binary, os.X_OK):
        return f"{name}: {pin['binary']} not produced (log {log_path})"
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    shutil.copyfile(binary, dest + ".part")
    os.chmod(dest + ".part", 0o755)
    os.replace(dest + ".part", dest)
    with open(stamp_path, "w") as f:
        f.write(stamp)
    return None


def checker_binary(name):
    return os.path.join(WORK, "tools", name, name)


def ref_binary(name):
    return os.path.join(WORK, "refs", name, name)


def cmd_tools(argv):
    missing = missing_programs(["gcc", "cc", "make"])
    if missing:
        note("missing programs: " + " ".join(missing))
        return verdict("FALLA tools", EXIT_SYSTEM)
    errors = [e for e in (build_one(n, p, checker_binary(n)) for n, p in pins.CHECKERS.items()) if e]
    for e in errors:
        note(e)
    if errors:
        return verdict("FALLA tools", EXIT_FAIL)
    return verdict("PASA tools", EXIT_PASS)


def cmd_refs(argv):
    total = len(pins.REFS)
    missing = missing_programs(["gcc", "g++", "make"])
    if missing:
        note("missing programs: " + " ".join(missing))
        return verdict(f"FALLA referencias 0/{total}", EXIT_SYSTEM)
    ok = 0
    for name, pin in pins.REFS.items():
        err = build_one(name, pin, ref_binary(name))
        if err:
            note(err)
        else:
            ok += 1
    if ok == total:
        return verdict(f"PASA referencias {ok}/{total}", EXIT_PASS)
    return verdict(f"FALLA referencias {ok}/{total}", EXIT_FAIL)
