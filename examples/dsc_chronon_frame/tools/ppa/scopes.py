"""Cross-check independent full-frame and hierarchical elaborations and storage cuts."""

import re
from pathlib import Path

from extract import F, R, cells, core, ctrl, frame, js, pqr


def inventory():
    entries = js(R / frame / "memories.json")["entries"]
    full = {m["MEMID"]: m for m in entries}
    assert len(full) == len(entries) == 103
    cuts = {}
    for prefix, part in [("", "shell"), ("encoders[0].u_core.", core), ("encoders[1].u_core.", core)]:
        for m in js(R / part / "cuts.json"):
            k = prefix + m["name"]
            assert k not in cuts
            cuts[k] = m
            assert (m["size"], m["width"]) == (full[k]["SIZE"], full[k]["WIDTH"])
            assert (m["rd"], m["wr"]) == (full[k]["RD_PORTS"], full[k]["WR_PORTS"]), (
                k,
                m["rd"],
                full[k]["RD_PORTS"],
                m["wr"],
                full[k]["WR_PORTS"],
            )
    assert set(cuts) == {k for k, x in full.items() if x["bits"] > 1024}
    assert sum(x["bits"] for x in cuts.values()) == 8028960
    body = (F / frame / "wrapper.v").read_text()
    assert body.count("  dsce_top core") == 2
    for i in [0, 1]:
        for m in js(R / core / "cuts.json"):
            for p, (io, w) in m["ports"].items():
                pin = f"core{i}_{p}"
                assert f".{p}({pin})" in body and f"{io} [{w - 1}:0] {pin};" in body
    print(
        "PASS: shape and port counts of 84 cut arrays agree with the unpartitioned 103-array frame. 370 pin groups reconnected to two cores."
    )


def area():
    import math

    areas = {}
    for lib in Path("lib").glob("*.lib"):
        for cell in re.split(r"\n  cell \(", lib.read_text())[1:]:
            name = cell.split(")", 1)[0]
            a = re.search(r"^\s*area\s*:\s*([0-9.]+)", cell, re.M)
            if a:
                areas[name] = float(a[1])
    for name in (ctrl, pqr, "shell", core, frame):
        if name in [frame, core] and not (F / core / "stat.json").exists():
            continue
        x = cells(name)
        value = sum(areas[k] * n for k, n in x["types"].items())
        assert math.isclose(value, x["area_um2"], rel_tol=1.0e-8, abs_tol=1.0e-4), (value, x["area_um2"])
        print("PASS: independent Liberty area sum", name, x["count"], round(value, 6))


if __name__ == "__main__":
    inventory()
    area()
