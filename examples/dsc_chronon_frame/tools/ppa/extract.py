"""Audit standard cell counts, timing, and power against the raw reports. No path or memory extrapolation."""

import collections
import json
import re
import sys
from functools import lru_cache
from pathlib import Path

from fields import decode

F, R = Path("fixed"), Path("results")
ctrl, pqr, core, frame = "dsce_slice_ctrl dsce_pred_quant_recon dsce_top dsce_frame_top".split()


def js(p):
    return json.loads(p.read_text())


def write(p, x):
    p.write_text(json.dumps(x, indent=2, ensure_ascii=False) + "\n")


@lru_cache(None)
def cells(name):
    if name == frame:
        c = cells(core)
        b = cells("shell")
        total = collections.Counter(b["types"])
        total.update({t: 2 * n for t, n in c["types"].items()})
        a = round(2 * c["area_um2"] + b["area_um2"], 6)
        s = round(2 * c["sequential_um2"] + b["sequential_um2"], 6)
    else:
        m = js(F / name / "stat.json")["modules"]["\\" + (frame if name == "shell" else name)]
        assert not m["num_memories"] and not m["num_processes"]
        total = collections.Counter(m["num_cells_by_type"])
        assert total.total() == m["num_cells"]
        if name == core:
            # Yosys carries a metadata record per flattened pair. It has no pins and emits no physical instance.
            assert total.pop("$scopeinfo", 0) in (0, 97)
        if name == "shell":
            assert total.pop("dsce_top") == 2
        a = m["area"]
        s = m["sequential_area"]
    assert all(x.endswith("_ASAP7_75t_R") for x in total), [x for x in total if "ASAP7" not in x]
    assert not any(k.startswith(("FAx", "HAx")) for k in total)
    out = dict(
        count=total.total(),
        registers=sum(n for t, n in total.items() if t.startswith("DFF")),
        area_um2=a,
        sequential_um2=s,
        types=total,
    )
    if name == frame:
        write(
            F / frame / "combined_cells.json",
            dict(formula="2 x dsce_top + shell, excluding the two placeholders counted in shell", **out),
        )
    return out


@lru_cache(None)
def registers(name):
    path = F / name / "mapped.v"
    out = {}
    reg = re.compile(r"^  DFF\w+ +(\S+) \(")
    q = re.compile(r"^    \.Q\(([^)]+)\)")
    cell = None
    with path.open() as f:
        for line in f:
            if line.startswith("  DFF"):
                cell = reg.match(line)[1]
            if cell and line.startswith("    .Q("):
                out[cell] = q.match(line)[1].strip()
                cell = None
    assert len(out) == cells(name)["registers"], (name, len(out))
    return out


def label(name, io):
    seg = io.split("/")
    if seg[-1] in ("Q", "D", "QN", "CLK") and len(seg) > 1:
        key = seg[-2]
        unit = (core if len(seg) > 2 and seg[0] in ("core0", "core1") else "shell") if name == frame else name
        if key in registers(unit):
            return "/".join(seg[:-2] + [decode(registers(unit)[key].lstrip(chr(92)).replace(" ", ""))])
    return decode(io)


def endpoints(name, body):
    m = re.search(r"^(\S+) +\([^)]+\) +(\S+) +\([^)]+\) +([0-9.-]+)\s*$", body, flags=re.M)
    if not m:
        return None
    return dict(pins=[m[1], m[2]], fields=[label(name, x) for x in [m[1], m[2]]], slack_ps=float(m[3]))


def parse(name):
    d = F / name
    s = (d / "timing.rpt").read_text()
    assert (
        not re.search(r"^Error", s, re.M)
        and "CONSTRAINT_CHECK 1" in s
        and "POWER_COMPLETE" in s
        and "TIMING_COMPLETE" in s
    )
    assert re.search(r"core_clk\s+4000[.]00", s) and "time 1ps" in s and "Power (Watts)" in s
    m = js(R / name / "memories.json")
    a = {k: v for k, v in cells(name).items() if k != "types"}
    out = dict(target=name, **a, raw_memory_bits=m["memory_bits"], memory_instances=m["memory_count"])
    part = [core, core, "shell"] if name == frame else [core] if name == core else []
    cuts = [q for p in part for q in js(R / p / "cuts.json")]
    out.update(excluded_arrays=len(cuts), excluded_bits=sum(q["bits"] for q in cuts))
    assert f"FIXED_Q_ACTIVITY {a['registers']} 0.5" in s
    if name != pqr:
        assert int(re.search("REGISTERS ([0-9]+)", s)[1]) == a["registers"]
    for mode in ("max", "min"):

        def number(k):
            return float(re.search(r"^" + k + " " + mode + r" ([-.0-9e+]+)", s, re.M)[1])

        w = number("worst slack")
        t = number("tns")
        n = int(number("NEGATIVE_ENDPOINTS"))
        assert (w < 0) == (t < 0) == (n > 0), (w, t, n)
        out[mode] = dict(
            worst_slack_ps=w,
            tns_ps=t,
            violating_endpoints=n,
            first_path=endpoints(name, s.split("TIMING " + mode)[1].split("TIMING")[0]),
        )
    out["worst_reg2reg"] = (
        endpoints(name, s.split("REG_TO_REG")[1].split("TIMING_COMPLETE")[0]) if "REG_TO_REG" in s else None
    )
    if name == frame and not out["worst_reg2reg"]:
        best = out["max"]["first_path"]
        if best and best["pins"][0].endswith("/Q") and best["pins"][1].endswith("/D"):
            out["worst_reg2reg"] = best
    out["endpoints"] = int(re.search("STA_ENDPOINTS ([0-9]+)", s)[1])
    power = list(map(float, re.search(r"^Total\s+(.*)", s, re.M)[1].split()[:4]))
    assert abs(sum(power[:3]) - power[3]) < max(1e-9, power[3] * 1e-5)
    out["vectorless_mW"] = {k: v * 1000 for k, v in zip(("internal", "switching", "leakage", "total"), power)}
    out["warnings"] = dict(collections.Counter(re.findall(r"^Warning (\d+)", s, re.M)))
    print(
        name,
        a["count"],
        a["area_um2"],
        a["registers"],
        out["max"],
        out["min"]["worst_slack_ps"],
        out["vectorless_mW"]["total"],
        out["warnings"],
    )
    write(d / "baseline.json", out)
    return out


if __name__ == "__main__":
    rows = [parse(k) for k in (sys.argv[1:] or [ctrl, pqr, core, frame])]
    if not sys.argv[1:]:
        alt = (F / "sanity/timing.rpt").read_text()
        assert (
            "NEGATIVE_ENDPOINTS max 39" in alt
            and abs(
                rows[0]["max"]["worst_slack_ps"]
                - float(re.search("worst slack max ([-.0-9]+)", alt)[1])
                - 3500
            )
            < 0.01
        )
        assert rows[3]["excluded_bits"] == 8028960 and rows[3]["raw_memory_bits"] == 8034940
        write(
            F / "baseline.json",
            dict(
                period_ps=4000,
                clock_MHz=250,
                method="ASAP7 RVT TT 0.7V 25C NLDM, pre-layout, zero I/O delay and no STA wire/load parasitics, vectorless primary input and register output activity=0.5, duty=0.5, large array boundaries excluded",
                rows=rows,
            ),
        )
