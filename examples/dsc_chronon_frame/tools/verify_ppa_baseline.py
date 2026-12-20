"""Recompute the published DSC tables from compact Yosys/OpenSTA reports, offline."""

import argparse
import json
import math
import re
from collections import Counter
from datetime import datetime
from pathlib import Path

from dsc_ppa import CORE, CTRL, FRAME, PQR, RECIPE, TARGETS, require, verdict
from dsc_resources import inventory_from_yosys, validate_receipt
from source_tree import DSC_REVISION, MANIFEST
from verify_frames import digest


def read(path):
    return json.loads(path.read_text())


def check_measurements(fixed):
    """Cross-check Yosys counts and actual OpenSTA reports in either output layout."""
    cells, areas = {}, {}
    for name in (CTRL, PQR, CORE, "shell"):
        mod = FRAME if name == "shell" else name
        stats = read(fixed / name / "stat.json")["modules"]["\\" + mod]
        kinds = Counter(stats["num_cells_by_type"])
        require(kinds.total() == stats["num_cells"], f"Cell totals for {name}")
        if name == "shell":
            require(kinds.pop(CORE) == 2, "Expected two slice instances")
        if name == CORE:
            require(kinds.pop("$scopeinfo", 0) in (0, 97), "Unexpected scope record count")
        require(all(k.endswith("_ASAP7_75t_R") for k in kinds), f"Unmapped primitive in {name}")
        cells[name], areas[name] = kinds, stats["area"]
    cells[FRAME] = cells[CORE] + cells[CORE] + cells["shell"]
    areas[FRAME] = 2 * areas[CORE] + areas["shell"]
    rows = read(fixed / "baseline.json")["rows"]
    for name, row in zip(TARGETS, rows, strict=True):
        report = (fixed / name / "timing.rpt").read_text()
        require(
            all(
                t in report
                for t in (
                    "CONSTRAINT_CHECK 1",
                    "TIMING_COMPLETE",
                    "POWER_COMPLETE",
                    "time 1ps",
                    "Power (Watts)",
                )
            ),
            f"Invalid STA: {name}",
        )
        require(
            re.search(r"core_clk\s+4000\.00", report)
            and not re.search(r"^Error|^Warning 2402", report, re.M),
            f"Clock or activity propagation error in {name}",
        )
        nreg = sum(v for k, v in cells[name].items() if k.startswith("DFF"))
        require(
            row["count"] == cells[name].total()
            and row["registers"] == nreg
            and math.isclose(row["area_um2"], areas[name], abs_tol=1.0e-5),
            f"Area or counts differ: {name}",
        )
        require(f"FIXED_Q_ACTIVITY {nreg} 0.5" in report, f"Missing activity setup: {name}")
        for mode in ("max", "min"):
            for tag, key in (
                ("worst slack", "worst_slack_ps"),
                ("tns", "tns_ps"),
                ("NEGATIVE_ENDPOINTS", "violating_endpoints"),
            ):
                val = float(re.search(rf"^{tag} {mode} (\S+)", report, re.M)[1])
                require(val == row[mode][key], f"STA mismatch: {name} {mode} {key}")
        require(
            row["endpoints"] == int(re.search(r"^STA_ENDPOINTS (\d+)", report, re.M)[1]), "Endpoint mismatch"
        )
        powers = re.search(r"^Total\s+(.*)", report, re.M)[1].split()
        for k, val in zip(("internal", "switching", "leakage", "total"), powers[:4], strict=True):
            require(math.isclose(row["vectorless_mW"][k], float(val) * 1000), f"Power mismatch: {name} {k}")

    # Same controller netlist, only the clock period changes from 4000 ps to 500 ps.
    sanity = (fixed / "sanity/timing.rpt").read_text()
    require(
        re.search(r"core_clk\s+500\.00", sanity)
        and abs(
            rows[0]["max"]["worst_slack_ps"]
            - float(re.search(r"^worst slack max (\S+)", sanity, re.M)[1])
            - 3500
        )
        < 0.01
        and "NEGATIVE_ENDPOINTS max 39" in sanity,
        "Clock sanity check failed",
    )
    return rows


def check_evidence(root):
    manifest = read(root / "measurement.json")
    require(manifest["inputs"]["revision"] == DSC_REVISION, "Unexpected RTL revision")
    require(manifest["status"] == "completed", "Measurement did not complete")
    inputs, gate = manifest["inputs"], manifest["simulator_gate"]
    require(inputs["clock_sha256"] == (RECIPE / "constraint.sha256").read_text().strip(), "Wrong SDC")
    cal, test = [{(f["suite"], f["frame"]) for f in gate[stage]} for stage in ("calibration", "verification")]
    require(
        cal
        and len(cal) == len(gate["calibration"])
        and cal.isdisjoint(test)
        and len(test) == len(gate["verification"]) == inputs["cases"] > 0
        and gate["checks_passed"] == inputs["checks"] > 0
        and inputs["cycles"] > 0,
        "Invalid frame or CK counts",
    )
    files = {p.relative_to(root).as_posix() for p in (root / "fixed").rglob("*") if p.is_file()}
    require(files == set(manifest["reports"]), "Incomplete report inventory")
    for name, checksum in manifest["reports"].items():
        require(digest(root / name) == checksum, f"Changed evidence: {name}")
    # This bundle uses the same fixed/ layout as the original working directory.
    result = verdict(root)
    require(all(manifest[k] == v for k, v in result.items()), "Inconsistent published verdict")
    steps = manifest["steps"]
    require(
        steps and all(r["status"] == "completed" and r["seconds"] >= 0 for r in steps),
        "Incomplete cost record",
    )
    elapsed = datetime.fromisoformat(manifest["ended"]) - datetime.fromisoformat(manifest["started"])
    require(
        abs(elapsed.total_seconds() - manifest["wall_seconds"]) < 1.1
        and abs(sum(r["seconds"] for r in steps) - manifest["seconds"]) < 2,
        "Inconsistent elapsed time",
    )

    fixed = root / "fixed"
    rows = check_measurements(fixed)
    top = rows[-1]
    queries = (fixed / CORE / "probes.rpt").read_text()
    paths = read(fixed / CORE / "paths_by_signal.json")
    require(
        "TARGETS_COMPLETE" in queries and set(paths) == {"bp_low", "residual", "mid_error"},
        "Missing targeted paths",
    )
    for key, path in paths.items():
        group = queries.partition("QUERY " + key + "\n")[2].partition("QUERY ")[0]
        start, end = map(re.escape, path["pins"])
        hit = re.search(rf"^{start}\s+\([^)]+\)\s+{end}\s+\([^)]+\)\s+(\S+)", group, re.M)
        require(hit and float(hit[1]) == path["slack_ps"], f"Mismatch in {key} path")
    timing = (fixed / FRAME / "critical.rpt").read_text()
    arrival = float(re.search(r"([\d.]+)\s+data arrival time", timing)[1])
    required = float(re.search(r"([\d.]+)\s+data required time", timing)[1])
    require(
        all(pin in timing for pin in top["max"]["first_path"]["pins"])
        and abs(required - arrival - top["max"]["worst_slack_ps"]) < 0.01,
        "Critical path accounting",
    )
    result["resources"] = inventory_from_yosys(fixed / FRAME / "memories.json", None, top)
    preflight = root.parent / "resources/resources.json"
    if preflight.is_file():
        rtl = {k: v for k, v in read(MANIFEST)["files_sha256"].items() if k.startswith("rtl/")}
        early = validate_receipt(preflight, rtl, None)
        require(early["summary"]["shape_sha256"] == result["resources"]["shape_sha256"],
                "Slang and Yosys disagree about array paths, widths or depths")
        result["resources"]["slang_shapes_matched"] = True
    widths = read(fixed / CORE / "work_q.json")
    pqr = read(fixed / PQR / "output_bits.json")
    require(
        sum(widths["counts"].values()) == widths["width"] == pqr["computed"] + pqr["feedthrough"] == 31872
        and widths["total_dff"] == rows[2]["registers"]
        and sum(widths["independent_Q_by_signal"].values()) == widths["unique_q"]
        and pqr["violations"] == rows[1]["max"]["violating_endpoints"],
        "Width evidence mismatch",
    )
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--evidence", type=Path, default=Path(__file__).resolve().parents[1] / "evidence/ppa")
    data = check_evidence(parser.parse_args().evidence)
    print(json.dumps({"evidence_consistent": True, **data}, ensure_ascii=False, indent=2))
