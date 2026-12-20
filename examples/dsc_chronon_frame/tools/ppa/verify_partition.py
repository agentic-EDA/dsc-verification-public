"""Independently verify data connectivity before technology mapping."""

import collections
import re
from pathlib import Path

d = Path("results/dsce_top")


def readcells(s, pat):
    for m in re.finditer(r"^  cell (" + pat + r") \S+[^\n]*\n(.*?)^  end\n", s, re.M | re.S):
        par = dict(re.findall(r"^    parameter \\(\w+) (\S+)$", m[2], re.M))
        con = {k: v.split("  #")[0] for k, v in re.findall(r"^    connect \\(\w+) (.*)$", m[2], re.M)}
        yield m[1], par, con, m[0]


def terms(cells):
    for kind, p, c, _ in cells:
        yield kind, tuple(sorted(p.items())), tuple(sorted(c.items()))


def verify():
    old = (d / "boundary.il").read_text()
    new = (d / "part.il").read_text()
    pat = r"\$div|\$mod|\\pair_div_mod"
    orig = list(readcells(old, pat))
    fact = list(readcells(new, pat))
    for group, s in [(orig, old), (fact, new)]:
        for _, _, _, raw in group:
            s = s.replace(raw, "", 1)
        if group is orig:
            ref = s
        else:
            assert s == ref
    pair = list(readcells((d / "pair.il").read_text(), r"\$div|\$mod"))
    flat = []
    count = 0
    for k, p, c, raw in fact:
        if k != r"\pair_div_mod":
            flat.append((k, p, c, raw))
            continue
        count += 1
        assert not p and sorted(c) == ["A", "D", "M"]
        for op, params, pins, _ in pair:
            flat.append(
                (op, params, {n: (c[v[1:]] if v.startswith("\\") else v) for n, v in pins.items()}, "")
            )
    assert (
        count == 97
        and len(orig) == 208
        and collections.Counter(terms(orig)) == collections.Counter(terms(flat))
    )
    print(
        "PASS: 97 div/mod groups re-expanded to exactly the original 208 operators, widths, signedness, inputs and outputs. All other RTLIL text identical."
    )


if __name__ == "__main__":
    verify()
