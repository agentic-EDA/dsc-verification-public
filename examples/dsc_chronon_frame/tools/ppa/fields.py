"""Decode packed struct bit positions using the RTL's fixed SystemVerilog layout."""

import itertools
import json
import re
from pathlib import Path


def fields():
    src = Path("input/dsce_types_pkg.sv").read_text()
    structs = {}
    for body, typ in re.findall(r"typedef struct packed \{([^}]*)\}\s+(\w+);", src):
        if typ == "code_t":
            continue
        buf = []
        for stmt in body.split(";"):
            if not stmt.strip():
                continue
            t, rest = re.fullmatch(r"(int signed|logic|\w+_t)\s+(.*)", stmt.strip()).groups()
            dims = re.findall(r"\[(\d+):(\d+)\]", rest)
            keys = rest.rsplit("]", 1)[-1].strip().split(",")
            if t == "logic":
                assert dims.pop() == ("31", "0")
            else:
                assert t == "int signed" or t in structs
            for key in keys:
                for xs in itertools.product(*(range(int(a), int(b) + 1) for a, b in dims)):
                    k = key.strip() + "".join("[" + str(x) + "]" for x in xs)
                    buf.extend([k + "." + s for s in structs[t]] if t in structs else [k])
        structs[typ] = buf
    assert len(structs["work_t"]) * 32 == 31872
    return {t: x[::-1] for t, x in structs.items()}


table = fields()


def decode(signal):
    m = re.fullmatch(r"(.*?)(work_q|request|result|cfg_payload|cfg)\[(\d+)\]", signal)
    if not m:
        return signal
    idx = int(m[3])
    names = table["cfg_t" if "cfg" in m[2] else "work_t"]
    if idx >= len(names) * 32:
        return signal
    return f"{m[1]}{m[2]}.{names[idx // 32]}[{idx % 32}]"


if __name__ == "__main__":
    print(decode("request[19361]"), decode("result[24417]"))
    work = table["work_t"]
    d = Path("results/dsce_top")
    bits = set()
    ns = 0
    for l in (d / "reduced.il").open():
        if not l.startswith("    connect \\Q ") or "work_q" not in l:
            continue
        m = re.search(r"# \\Q \\work_q \[(\d+)(?::(\d+))?\]", l)
        assert m, l[:120]
        lo = int(m[2] or m[1])
        hi = int(m[1])
        bits.update(range(lo, hi + 1))
        ns += hi - lo + 1
    assert len(bits) == ns
    print("work_q bits connected to register Q in reduced core", ns)
    out = [
        dict(
            field=name,
            lsb=i * 32,
            msb=i * 32 + 31,
            q_bits=sum(x in bits for x in range(i * 32, (i + 1) * 32)),
        )
        for i, name in enumerate(work)
    ]
    (d / "fields.json").write_text(json.dumps(out, indent=1) + "\n")
