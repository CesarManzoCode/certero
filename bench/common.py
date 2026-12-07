"""Shared helpers of the bench: paths, verdicts, hashing, downloads and commands."""
import hashlib
import os
import shutil
import subprocess
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.join(ROOT, "work")
DL = os.path.join(WORK, "dl")
BUILD = os.path.join(WORK, "build")
INSTANCES = os.path.join(WORK, "instances")

EXIT_PASS, EXIT_FAIL, EXIT_SYSTEM = 0, 1, 77

USER_AGENT = "certero-bench/1"


def verdict(line, code):
    """Print the verdict as the last stdout line and return the exit code."""
    sys.stdout.flush()
    print(line, flush=True)
    return code


def note(msg):
    print(msg, flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def download(url, dest, retries=3, timeout=120):
    """Download `url` to `dest` atomically (through `dest.part`). Raise OSError on failure."""
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    part = dest + ".part"
    last = None
    for _ in range(retries):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
            with urllib.request.urlopen(req, timeout=timeout) as r, open(part, "wb") as f:
                shutil.copyfileobj(r, f, 1 << 20)
            os.replace(part, dest)
            return
        except OSError as e:
            last = e
            if os.path.exists(part):
                os.remove(part)
    raise OSError(f"download of {url} failed: {last}")


def fetch_pinned(url, dest, sha256):
    """Make sure `dest` exists with the pinned sha256, downloading it if needed.

    Return None on success or an error message. A file whose hash does not match is deleted.
    """
    if os.path.exists(dest):
        if sha256_file(dest) == sha256:
            return None
        os.remove(dest)
    try:
        download(url, dest)
    except OSError as e:
        return str(e)
    got = sha256_file(dest)
    if got != sha256:
        os.remove(dest)
        return f"{os.path.basename(dest)}: sha256 {got}, expected {sha256}; file deleted"
    return None


def run_logged(argv, cwd, log):
    """Run a command, appending its stdout and stderr to the open file `log`. Return the exit code."""
    log.write(f"$ (cd {cwd} && {' '.join(argv)})\n")
    log.flush()
    # PWD follows cwd as after a shell `cd`: Glucose's Makefile derives its root from $(PWD).
    env = dict(os.environ, PWD=os.path.abspath(cwd))
    try:
        return subprocess.run(argv, cwd=cwd, env=env, stdout=log,
                              stderr=subprocess.STDOUT).returncode
    except OSError as e:
        log.write(f"cannot run {argv[0]}: {e}\n")
        return -1
