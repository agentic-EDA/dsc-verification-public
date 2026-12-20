import collections
import json
import pathlib
import re
import sys


def memlist(lines):
    active = False
    for l in lines:
        if l.startswith("  cell $mem_v2 "):
            m = {}
            active = True
        if not active:
            continue
        if l.startswith("    parameter "):
            _, k, v = l.strip().split(maxsplit=2)
            k = k[1:]
            if k == "MEMID":
                m[k] = v.strip('"').lstrip("\\")
            if k in [
                "WIDTH",
                "SIZE",
                "ABITS",
                "RD_PORTS",
                "WR_PORTS",
                "RD_CLK_ENABLE",
                "WR_CLK_ENABLE",
                "OFFSET",
            ]:
                m[k] = int(v.split("'")[1], 2) if "'" in v else int(v)
        if l == "  end\n":
            active = False
            m["bits"] = m["WIDTH"] * m["SIZE"]
            yield m


for top in sys.argv[1:]:
    root = pathlib.Path("results", top)
    base = list(memlist(open(root / "design.il")))
    stats = json.load(open(root / "base.json"))["modules"]
    st = stats["\\" + top]
    types = st["num_cells_by_type"]
    assert len(base) == types.get("$mem_v2", 0)
    regs = sum(int(k.split("_")[-1]) * n for k, n in types.items() if k.startswith("$dff_"))
    by = collections.Counter()
    sizes = collections.Counter()
    for m in base:
        path = re.sub(r"^encoders\[\d\]\.u_core\.", "core/", m["MEMID"]).split(".")[0]
        by[path] += m["bits"]
        sizes[(m["SIZE"], m["WIDTH"], m["RD_PORTS"], m["WR_PORTS"])] += 1
    out = dict(
        top=top,
        raw_cells=st["num_cells"],
        register_bits=regs,
        memory_count=len(base),
        memory_bits=sum(by.values()),
        memory_by_hierarchy=by,
    )
    print(out, sizes)
    out["entries"] = base
    (root / "memories.json").write_text(json.dumps(out, indent=2) + "\n")
