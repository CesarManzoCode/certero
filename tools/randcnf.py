#!/usr/bin/env python3
"""Random k-CNF generator of vault/CONTRACT.md annex D.

Usage: randcnf.py N K SEED OUT

Ratio 4.26, splitmix64 stream; the output is defined byte for byte by the annex.
"""
import sys

MASK = (1 << 64) - 1


class SplitMix64:
    def __init__(self, seed):
        self.state = seed & MASK

    def next(self):
        self.state = (self.state + 0x9E3779B97F4A7C15) & MASK
        z = self.state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK
        return z ^ (z >> 31)


def generate(n, k, seed):
    """Return the CNF text as bytes."""
    m = (426 * n + 50) // 100
    rng = SplitMix64(seed)
    out = [f"p cnf {n} {m}\n"]
    for _ in range(m):
        vs = []
        while len(vs) < k:
            v = 1 + rng.next() % n
            if v not in vs:
                vs.append(v)
        lits = [-v if rng.next() & 1 else v for v in vs]
        out.append(" ".join(map(str, lits)) + " 0\n")
    return "".join(out).encode("ascii")


def main(argv):
    if len(argv) != 5:
        print("usage: randcnf.py N K SEED OUT", file=sys.stderr)
        return 2
    try:
        n, k, seed = int(argv[1]), int(argv[2]), int(argv[3])
    except ValueError:
        print("randcnf.py: N, K and SEED must be integers", file=sys.stderr)
        return 2
    if n < 1 or k < 1 or k > n or seed < 0:
        print("randcnf.py: need 1 <= K <= N and SEED >= 0", file=sys.stderr)
        return 2
    with open(argv[4], "wb") as f:
        f.write(generate(n, k, seed))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
