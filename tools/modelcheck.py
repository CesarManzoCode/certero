#!/usr/bin/env python3
"""Independent model checker (vault/CONTRACT.md §5.3).

Usage: modelcheck.py CNF OUTPUT

Reads the `v` lines of OUTPUT as a set of literals, then streams CNF line by line with the
token semantics of §2.1 and checks that every clause has a true literal. Prints `MODEL OK`
and exits 0, or prints `MODEL BAD <reason>` and exits 1. Shares no code with src/.
"""
import sys


class Bad(Exception):
    pass


def read_model(path):
    """Return {var: bool} from the `v` lines of a solver output."""
    value = {}
    seen_v = False
    with open(path, "rb") as f:
        for raw in f:
            toks = raw.split()
            if not toks or toks[0] != b"v":
                continue
            seen_v = True
            for tok in toks[1:]:
                try:
                    lit = int(tok)
                except ValueError:
                    raise Bad(f"non-integer token {tok.decode(errors='replace')!r} in v line")
                if lit == 0:
                    continue
                var, val = abs(lit), lit > 0
                if value.get(var, val) != val:
                    raise Bad(f"contradictory literals {var} and -{var}")
                value[var] = val
    if not seen_v:
        raise Bad("no v line")
    return value


def check_cnf(path, value):
    """Stream the clauses of CNF and raise Bad on the first clause without a true literal."""
    nvars = None
    index = 0
    satisfied = False
    open_clause = False
    with open(path, "rb") as f:
        for lineno, raw in enumerate(f, 1):
            toks = raw.split()
            if not toks:
                continue
            if toks[0].startswith(b"c"):
                continue
            if toks[0] == b"p":
                if nvars is not None:
                    raise Bad(f"second header at line {lineno}")
                if len(toks) != 4 or toks[1] != b"cnf":
                    raise Bad(f"bad header at line {lineno}")
                try:
                    nvars = int(toks[2])
                    int(toks[3])
                except ValueError:
                    raise Bad(f"bad header at line {lineno}")
                continue
            if nvars is None:
                raise Bad(f"clause before header at line {lineno}")
            for tok in toks:
                try:
                    lit = int(tok)
                except ValueError:
                    raise Bad(f"non-integer token {tok.decode(errors='replace')!r} at line {lineno} of CNF")
                if lit == 0:
                    index += 1
                    if not satisfied:
                        raise Bad(f"clause {index} falsified")
                    satisfied = False
                    open_clause = False
                    continue
                if abs(lit) > nvars:
                    raise Bad(f"literal {lit} exceeds header variables {nvars} at line {lineno}")
                open_clause = True
                if value.get(abs(lit)) == (lit > 0):
                    satisfied = True
    if nvars is None:
        raise Bad("missing header")
    if open_clause:
        index += 1
        if not satisfied:
            raise Bad(f"clause {index} falsified")


def main(argv):
    if len(argv) != 3:
        print("MODEL BAD usage: modelcheck.py CNF OUTPUT")
        return 1
    try:
        value = read_model(argv[2])
        check_cnf(argv[1], value)
    except Bad as e:
        print(f"MODEL BAD {e}")
        return 1
    except OSError as e:
        print(f"MODEL BAD cannot read {e.filename}: {e.strerror}")
        return 1
    print("MODEL OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
