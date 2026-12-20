"""Replay UCAgent frame tests on Chronon, project C reference outputs, and original RTL."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import shutil
import subprocess

from frame_checks import TRACE_FIELDS
from verify_frames import check_frame, check_suite, digest, write_report


CHANNELS = {
    "pps": ("pps_valid", "pps_ready", "pps_data"),
    "payload": ("out_valid", "out_ready", "keep", "data"),
    "chunk": ("chunk_valid", "chunk_ready", "chunk_bytes"),
}
CHECK_GROUP = {
    "encoded_frame": "FUNCTION",
    "rtl_trace": "CYCLE",
    **{f"{channel}_hold": "CYCLE" for channel in CHANNELS},
}
CK_ID = re.compile(r"CK-[A-Z0-9]+(?:-[A-Z0-9]+)*")
CASE_ID = re.compile(r"[a-z][a-z0-9-]{0,47}")


def load_checks(plan, mapping):
    checks = json.loads(mapping.read_text())
    if not isinstance(checks, dict) or set(checks) != set(CHECK_GROUP):
        raise ValueError(f"checks.json must map these assertions to CK IDs: {', '.join(CHECK_GROUP)}")
    if any(not isinstance(value, str) or not CK_ID.fullmatch(value) for value in checks.values()):
        raise ValueError("Use distinct CK-NAME IDs with uppercase letters and digits.")
    groups = []
    registered = {}
    current_group = None
    has_function = False
    for line in plan.read_text().splitlines():
        if match := re.fullmatch(r"<FG-(FUNCTION|CYCLE)>", line.strip()):
            current_group = match[1]
            groups.append(current_group)
            has_function = False
        elif re.fullmatch(r"<FC-[A-Z0-9-]+>", line.strip()):
            has_function = True
        elif match := re.fullmatch(r"- <(CK-[A-Z0-9-]+)>\s+\S.*", line.strip()):
            if not current_group or not has_function or match[1] in registered:
                raise ValueError(f"Duplicate CK or missing FG/FC heading: {match[1]}")
            registered[match[1]] = current_group
    expected = {identifier: CHECK_GROUP[assertion] for assertion, identifier in checks.items()}
    if groups != ["FUNCTION", "CYCLE"] or len(expected) != len(checks) or registered != expected:
        missing = sorted(set(expected) - set(registered))
        raise ValueError(
            f"Expected standalone <FG-FUNCTION> then <FG-CYCLE> and <FC-NAME> under each section. "
            f"Write each CK bullet with literal angle brackets, e.g. - <CK-EXAMPLE> description. "
            f"Observed groups: {groups}; missing CK tags: {missing}; observed CK groups: {registered}"
        )
    return checks


def load_cases(path, checks, fixtures):
    document = json.loads(path.read_text())
    rows = document.get("cases") if isinstance(document, dict) and set(document) == {"cases"} else None
    if not isinstance(rows, list) or not 3 <= len(rows) <= 6:
        raise ValueError("stimulus.json needs a cases array of 3 to 6 scenarios.")
    covered, names, combinations, suites = set(), set(), set(), set()
    for case in rows:
        if not isinstance(case, dict) or set(case) != {"id", "suite", "frame", "ready", "checks"}:
            raise ValueError("Each case needs id, suite, frame, ready, and checks.")
        name, suite, frame = case["id"], case["suite"], case["frame"]
        if not isinstance(name, str) or not CASE_ID.fullmatch(name) or name in names:
            raise ValueError("Each case needs a unique lowercase ID.")
        names.add(name)
        if not isinstance(suite, str) or type(frame) is not int or (suite, frame) not in fixtures:
            raise ValueError(f"{name}: select a suite and frame from the case catalog.")
        suites.add(suite)
        selected = case["checks"]
        if not isinstance(selected, list) or any(not isinstance(item, str) for item in selected):
            raise ValueError(f"{name}: checks must be an array of CK IDs.")
        if len(set(selected)) != len(selected) or set(selected) - set(checks.values()):
            raise ValueError(f"{name}: checks must be distinct IDs from the accepted plan.")
        if not {checks["encoded_frame"], checks["rtl_trace"]}.issubset(selected):
            raise ValueError(f"{name}: include the encoded_frame and rtl_trace CK IDs.")
        covered.update(selected)
        windows = validate_ready(case["ready"], name)
        for channel, (_, _, blocked) in zip(CHANNELS, windows, strict=True):
            if checks[f"{channel}_hold"] in selected and not blocked:
                raise ValueError(f"{name}: {channel} is never backpressured.")
        combination = (suite, frame, tuple(windows))
        if combination in combinations:
            raise ValueError(f"{name}: duplicate input and timing.")
        combinations.add(combination)
    if len(suites) < 2 or covered != set(checks.values()):
        raise ValueError("Use at least two distinct encoder configurations and cover every CK.")
    return rows


def validate_ready(ready, name):
    if not isinstance(ready, dict) or set(ready) != set(CHANNELS):
        raise ValueError(f"{name}: specify pps, payload, and chunk ready windows.")
    windows = []
    for channel in CHANNELS:
        window = ready[channel]
        if not isinstance(window, dict) or set(window) != {"period", "start", "blocked"}:
            raise ValueError(f"{name}: each window needs period, start, blocked.")
        period, start, blocked = (window[key] for key in ("period", "start", "blocked"))
        if any(type(value) is not int for value in (period, start, blocked)) or not (
            1 <= period <= 1024 and 0 <= start < period and 0 <= blocked < period and start + blocked <= period
        ):
            raise ValueError(f"{name}: invalid {channel} window.")
        windows.append((period, start, blocked))
    return tuple(windows)


def materialize_case(inputs, output, case, fixtures):
    name, suite, frame = case["id"], case["suite"], case["frame"]
    local = output / "inputs" / name
    local.mkdir(parents=True)
    files = {}
    for prefix, suffix in (("cfg", ".hex"), ("pixels", ".hex"), ("frame", ".dsc"), ("frame", ".dsc.cfgwords")):
        original, copied = f"{prefix}_{frame}{suffix}", f"{prefix}_0{suffix}"
        shutil.copyfile(inputs / suite / original, local / copied)
        files[copied] = fixtures[suite, frame]["files_sha256"][original]
    ready = local / "ready.txt"
    ready.write_text("".join(
        " ".join(str(case["ready"][channel][key]) for key in ("period", "start", "blocked")) + "\n"
        for channel in CHANNELS
    ))
    return {"suite": name, "frame": 0, "files_sha256": files}, ready


def hold_witnesses(trace, channels):
    """Check valid/payload retention and subsequent handshake for selected channels."""
    pending = {}
    violations = {}
    witnesses = {channel: {"stall_cycles": 0, "first_release": None} for channel in channels}
    indexes = {name: i for i, name in enumerate(TRACE_FIELDS)}
    with trace.open() as stream:
        for line in stream:
            values = list(map(int, line.split()))
            cycle = values[0]
            for channel in channels:
                valid, ready, *fields = (values[indexes[field]] for field in CHANNELS[channel])
                sample = tuple(fields)
                if channel in pending:
                    first_cycle, held = pending[channel]
                    if not valid or held != sample:
                        violations.setdefault(channel, {"cycle": cycle, "reason": "valid or data changed while held"})
                        del pending[channel]
                    elif ready:
                        if witnesses[channel]["first_release"] is None:
                            witnesses[channel]["first_release"] = {
                                "stall_from": first_cycle, "accepted_at": cycle, "values": fields,
                            }
                        del pending[channel]
                if valid and not ready:
                    witnesses[channel]["stall_cycles"] += 1
                    pending.setdefault(channel, (cycle, sample))
    for channel in channels:
        if channel in pending:
            violations.setdefault(channel, {"reason": "frame ended with a stalled transfer"})
        elif witnesses[channel]["first_release"] is None:
            violations.setdefault(channel, {"reason": "no stalled valid transfer was later accepted"})
    return {"observed": witnesses, "violations": violations, "passed": not violations}


def failure(case_id, error, log):
    message = log.read_text()[-1200:].strip() if log.is_file() else ""
    return {"id": case_id, "passed": False, "error": message or str(error)}


def evaluate(model, rtl, yaml, inputs, plan, mapping, stimulus, output, jobs=4):
    if jobs < 1:
        raise ValueError("jobs must be positive")
    output.mkdir(parents=True, exist_ok=False)
    checks = load_checks(plan, mapping)
    manifest = json.loads((inputs / "cases.json").read_text())
    fixtures = {(case["suite"], case["frame"]): case for case in manifest["cases"]}
    cases = load_cases(stimulus, checks, fixtures)
    hashes = {name: digest(path) for name, path in {
        "plan": plan, "checks": mapping, "stimulus": stimulus, "model": model,
        "rtl": rtl, "chronon_yaml": yaml, "source_case_manifest": inputs / "cases.json",
    }.items()}
    for path in (plan, mapping, stimulus):
        shutil.copyfile(path, output / path.name)
    staged = [materialize_case(inputs, output, case, fixtures) for case in cases]

    def functional(bundle):
        fixture, schedule = bundle
        name = fixture["suite"]
        try:
            return check_frame(model, output / "inputs", output, fixture, yaml, schedule)
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            return failure(name, error, output / "chronon" / name / "0/stderr.log")

    def cycle(row):
        case, (_, schedule) = row
        name = case["id"]
        channels = [channel for channel in CHANNELS if checks[f"{channel}_hold"] in case["checks"]]
        try:
            result, = check_suite(rtl, output / "inputs", output, name, 1, schedule)
            left = hold_witnesses(output / "chronon" / name / "0/ports.tsv", channels)
            right = hold_witnesses(output / "verilator" / name / "top-ports-0.tsv", channels)
            return result | {"id": name, "chronon_holds": left, "rtl_holds": right,
                             "passed": result["passed"] and left["passed"] and right["passed"]}
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            return failure(name, error, output / "verilator" / name / "stderr.log")

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        c_rows = list(pool.map(functional, staged))
        c_report = {"passed": all(row["passed"] for row in c_rows), "cases": c_rows}
        write_report(output / "functional.json", c_report)
        rtl_rows = list(pool.map(cycle, zip(cases, staged, strict=True))) if c_report["passed"] else []
    report = {
        "passed": c_report["passed"] and bool(rtl_rows) and all(row["passed"] for row in rtl_rows),
        "sha256": hashes, "ready_schedules_sha256": {
            case["id"]: digest(schedule) for case, (_, schedule) in zip(cases, staged, strict=True)
        }, "dsce_rtl_cmodel_revision": manifest["dsce_rtl_cmodel_revision"], "checks": checks,
        "project_c_passed": sum(row["passed"] for row in c_rows),
        "rtl_stage_run": bool(rtl_rows), "rtl_passed": sum(row["passed"] for row in rtl_rows),
        "cases": cases, "rtl_cycles": sum(row.get("top", {}).get("counts", {}).get("cycle", 0) for row in rtl_rows),
        "top_values": sum(row.get("top", {}).get("total_checked", 0) for row in rtl_rows),
        "slice_values": sum(row.get("slices", {}).get("total_checked", 0) for row in rtl_rows),
    }
    if rtl_rows:
        write_report(output / "rtl.json", {"passed": all(row["passed"] for row in rtl_rows), "cases": rtl_rows})
    write_report(output / "summary.json", report)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("model", "rtl", "yaml", "inputs", "plan", "checks", "stimulus", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--jobs", default=4, type=int)
    args = parser.parse_args()
    report = evaluate(args.model.resolve(), args.rtl.resolve(), args.yaml.resolve(), args.inputs.resolve(),
                      args.plan.resolve(), args.checks.resolve(), args.stimulus.resolve(), args.output.resolve(), args.jobs)
    print(json.dumps(report, ensure_ascii=False))
    return not report["passed"]


if __name__ == "__main__":
    raise SystemExit(main())
