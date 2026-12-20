"""Expose data pins of inferred storage (>1024 bits) at analysis boundary.
Keep small arrays in standard cells. No changes to RTL or sequential logic outside the arrays.
"""

import json
import re
import sys
from pathlib import Path

dest = Path("results") / sys.argv[1]
src = dest / (sys.argv[2] if len(sys.argv) > 2 else "design.il")
pinid = 0
cuts = []
f = open(src)
g = open(dest / "boundary.il", "w")
for line in f:
    if line.startswith("  wire "):
        m = re.search(r" (?:input|output|inout) (\d+) ", line)
        if m:
            pinid = max(pinid, int(m[1]))
    if not line.startswith("  cell $mem_v2 "):
        g.write(line)
        continue
    raw = [line]
    p = {}
    c = {}
    for l in f:
        raw.append(l)
        if l == "  end\n":
            break
        cmd, k, v = l.strip().split(maxsplit=2)
        k = k[1:]
        v = v.split("  #")[0]
        if cmd == "parameter":
            p[k] = v
        elif cmd == "connect":
            c[k] = v
        else:
            raise ValueError(l)

    def num(k):
        v = p[k]
        return int(v.split("'")[-1], 2) if "'" in v else int(v)

    width, size, rd, wr, ab = [num(k) for k in ("WIDTH", "SIZE", "RD_PORTS", "WR_PORTS", "ABITS")]
    if width * size <= 1024:
        g.writelines(raw)
        continue
    assert num("OFFSET") == 0 and num("RD_CLK_ENABLE") == 0 and num("WR_CLK_ENABLE") == 2**wr - 1, p
    assert c["RD_EN"] in [str(2**rd - 1), "-1", str(rd) + "'" + "1" * rd], c["RD_EN"]
    tag = f"cutmem{len(cuts):03}"
    r = dict(
        name=p["MEMID"].strip('"').lstrip("\\"),
        size=size,
        width=width,
        rd=rd,
        wr=wr,
        tag=tag,
        bits=width * size,
        ports={},
    )
    cuts.append(r)
    for role, n in [
        ("RD_DATA", rd * width),
        ("WR_DATA", wr * width),
        ("RD_ADDR", rd * ab),
        ("WR_ADDR", wr * ab),
        ("WR_EN", wr * width),
    ]:
        if not n:
            continue
        d = "input" if role == "RD_DATA" else "output"
        name = tag + "_" + role
        val = c[role]
        if role.endswith("ADDR") and (bits := (size - 1).bit_length()) < ab:
            tmp = "\\" + name + "_all"
            g.write(f"  wire width {n} {tmp}\n  connect {tmp} {val}\n")
            val = "{ " + " ".join(f"{tmp} [{i + bits - 1}:{i}]" for i in reversed(range(0, n, ab))) + " }"
            n = bits * (n // ab)
        r["ports"][name] = [d, n]
        pinid += 1
        g.write(f"  wire width {n} {d} {pinid} \\{name}\n")
        pair = f"{val} \\{name}" if d == "input" else f"\\{name} {val}"
        g.write(f"  connect {pair}\n")
g.close()
(dest / "cuts.json").write_text(json.dumps(cuts, indent=2) + "\n")
print(dest, len(cuts), sum(r["bits"] for r in cuts))
