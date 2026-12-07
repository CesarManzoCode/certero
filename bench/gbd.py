"""GBD instance hash (vault/RESEARCH.md §2, gbdc `GBDHash.h`).

MD5 of the normalized clause stream: each clause is its literals, each followed by a space, then
`0`; clauses are separated by one space; header and comment lines are skipped. Literals are
written in canonical decimal form, so spacing and line breaks do not change the hash.
"""
import hashlib


def gbd_hash(path):
    """Return the GBD hash of the uncompressed DIMACS file at `path`, reading it line by line."""
    md = hashlib.md5()
    sep = b""
    cur = []
    with open(path, "rb") as f:
        for raw in f:
            toks = raw.split()
            if not toks or toks[0][:1] in (b"c", b"p"):
                continue
            for tok in toks:
                lit = int(tok)
                if lit == 0:
                    md.update(sep + b"".join(b"%d " % x for x in cur) + b"0")
                    sep = b" "
                    cur = []
                else:
                    cur.append(lit)
    if cur:
        # Trailing literals without the final 0 form a last clause (§2.1).
        md.update(sep + b"".join(b"%d " % x for x in cur) + b"0")
    return md.hexdigest()
