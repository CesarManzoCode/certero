"""`fetch` subcommand: download every pinned input to work/dl/, verify it and extract instances.

- SATLIB tarballs (annex B) -> work/dl/satlib/<tarball>, extracted to work/instances/<set>/ with
  flat names; files of the random sets are cut before the first line starting with `%` (D40).
- Sources of the references and checkers -> work/dl/refs/<name>.tar.gz (codeload tarballs).
- meta.db -> work/dl/meta.db.
- Main 2025 selection (annex A) -> work/dl/main/<hash>.cnf.xz, decompressed to
  work/instances/main/<hash>.cnf and checked against its GBD hash.

Nothing that already exists and verifies is downloaded again.
"""
import lzma
import os
import shutil
import tarfile

from bench import pins
from bench.common import (DL, EXIT_FAIL, EXIT_PASS, INSTANCES, download, fetch_pinned, note,
                          verdict)
from bench.gbd import gbd_hash


def cut_percent(data):
    """Cut a SATLIB file before its first line starting with `%` (D40)."""
    pos = 0
    for line in data.splitlines(keepends=True):
        if line.startswith(b"%"):
            return data[:pos]
        pos += len(line)
    return data


def tarball_name(path):
    return path.rsplit("/", 1)[1]


def satlib_path(path):
    return os.path.join(DL, "satlib", tarball_name(path))


def source_path(name):
    return os.path.join(DL, "refs", name + ".tar.gz")


def source_pin(name):
    return pins.REFS.get(name) or pins.CHECKERS[name]


def fetch_source(name):
    """Make sure the pinned source tarball of a reference or checker is present. Return error or None."""
    pin = source_pin(name)
    url = pins.CODELOAD.format(repo=pin["repo"], commit=pin["commit"])
    return fetch_pinned(url, source_path(name), pin["sha256"])


def write_if_changed(path, data):
    try:
        with open(path, "rb") as f:
            if f.read() == data:
                return
    except OSError:
        pass
    tmp = path + ".part"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def extract_set(set_name):
    """Extract every tarball of a SATLIB set to work/instances/<set>/. Return list of errors."""
    errors = []
    dest = os.path.join(INSTANCES, set_name)
    os.makedirs(dest, exist_ok=True)
    written = {}
    for path, _sha, s in pins.SATLIB_TARBALLS:
        if s != set_name:
            continue
        family = tarball_name(path)[:-len(".tar.gz")]
        with tarfile.open(satlib_path(path), "r:gz") as t:
            for m in t:
                if not m.isfile() or not m.name.endswith(".cnf"):
                    continue
                base = os.path.basename(m.name)
                if base in written:
                    errors.append(f"{set_name}: {base} appears in {written[base]} and {family}")
                    continue
                if set_name == "dimacs" and f"{family}/{base}" not in pins.DIMACS_EXPECTED:
                    errors.append(f"dimacs: {family}/{base} is not in annex C")
                    continue
                data = t.extractfile(m).read()
                if set_name in pins.RANDOM_SETS:
                    data = cut_percent(data)
                write_if_changed(os.path.join(dest, base), data)
                written[base] = family
    for name in os.listdir(dest):
        if name not in written:
            os.remove(os.path.join(dest, name))
    if len(written) != pins.SET_SIZES[set_name]:
        errors.append(f"{set_name}: {len(written)} files, expected {pins.SET_SIZES[set_name]}")
    if set_name == "dimacs":
        missing = sorted(k for k in pins.DIMACS_EXPECTED if k.split("/", 1)[1] not in written)
        if missing:
            errors.append(f"dimacs: missing {', '.join(missing[:5])}")
    return errors


def fetch_satlib():
    errors = []
    failed_sets = set()
    for path, sha, s in pins.SATLIB_TARBALLS:
        err = fetch_pinned(pins.SATLIB_BASE + path, satlib_path(path), sha)
        if err:
            errors.append(err)
            failed_sets.add(s)
    for s in pins.SET_SIZES:
        if s not in failed_sets:
            errors.extend(extract_set(s))
    return errors


def fetch_main_instance(h):
    """Download, decompress and check one Main instance. Return error or None."""
    xz = os.path.join(DL, "main", h + ".cnf.xz")
    cnf = os.path.join(INSTANCES, "main", h + ".cnf")
    stamp = os.path.join(DL, "main", h + ".verified")
    os.makedirs(os.path.dirname(cnf), exist_ok=True)
    if os.path.exists(cnf):
        st = os.stat(cnf)
        sig = f"{st.st_size} {st.st_mtime_ns}\n"
        try:
            with open(stamp) as f:
                if f.read() == sig:
                    return None
        except OSError:
            pass
        if gbd_hash(cnf) == h:
            with open(stamp, "w") as f:
                f.write(sig)
            return None
        os.remove(cnf)
    if not os.path.exists(xz):
        try:
            download(pins.GBD_FILE_URL.format(hash=h), xz)
        except OSError as e:
            return str(e)
    part = cnf + ".part"
    try:
        with lzma.open(xz, "rb") as src, open(part, "wb") as dst:
            shutil.copyfileobj(src, dst, 1 << 20)
    except (lzma.LZMAError, EOFError, OSError) as e:
        for p in (xz, part):
            if os.path.exists(p):
                os.remove(p)
        return f"{h}: cannot decompress ({e}); files deleted"
    try:
        got = gbd_hash(part)
    except ValueError as e:
        got = f"unparsable ({e})"
    if got != h:
        os.remove(xz)
        os.remove(part)
        return f"{h}: GBD hash {got}; files deleted"
    os.replace(part, cnf)
    st = os.stat(cnf)
    with open(stamp, "w") as f:
        f.write(f"{st.st_size} {st.st_mtime_ns}\n")
    return None


def fetch_all():
    """Run every fetch step and return the list of errors."""
    errors = fetch_satlib()
    for name in list(pins.REFS) + list(pins.CHECKERS):
        err = fetch_source(name)
        if err:
            errors.append(err)
    err = fetch_pinned(pins.META_DB_URL, os.path.join(DL, "meta.db"), pins.META_DB_SHA256)
    if err:
        errors.append(err)
    for h, _result, _family, _size in pins.MAIN_INSTANCES:
        err = fetch_main_instance(h)
        if err:
            errors.append(err)
    return errors


def cmd_fetch(argv):
    errors = fetch_all()
    for e in errors:
        note(e)
    if errors:
        return verdict("FALLA fetch", EXIT_FAIL)
    return verdict("PASA fetch", EXIT_PASS)
