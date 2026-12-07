"""`license` subcommand: LICENSE must be the MIT text (criterion C02, SPDX `MIT`)."""
import os
import re

from bench.common import EXIT_FAIL, EXIT_PASS, ROOT, note, verdict

MIT_BODY = """Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE."""

COPYRIGHT = re.compile(r"Copyright \(c\) \d{4}(-\d{4})? \S.*")


def words(text):
    return text.split()


def license_error(text):
    """Return None if `text` is the MIT license, otherwise the reason."""
    paras = [p.strip() for p in text.strip().split("\n\n")]
    if len(paras) < 3 or paras[0] != "MIT License":
        return "first line is not `MIT License`"
    if not COPYRIGHT.fullmatch(paras[1]):
        return "missing copyright line"
    if words("\n\n".join(paras[2:])) != words(MIT_BODY):
        return "body differs from the MIT text"
    return None


def cmd_license(argv):
    path = os.path.join(ROOT, "LICENSE")
    try:
        with open(path, encoding="utf-8") as f:
            err = license_error(f.read())
    except OSError as e:
        err = f"cannot read LICENSE: {e.strerror}"
    if err:
        note(err)
        return verdict("FALLA licencia MIT", EXIT_FAIL)
    return verdict("PASA licencia MIT", EXIT_PASS)
