"""Evaluate the original DSC RTL after calibration and held-out verification.

One fixed ASAP7 RVT TT mapping. The PPA completion status and timing verdict
are independent. No model calls, RTL edits, or in-place updates to older runs.
"""

import os
import platform
import resource
import shutil
import signal
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

from dsc_qualification import (
    case_catalog,
    case_evidence,
    read_gate,
    read_json,
    require_distinct_frames,
)
from dsc_resources import budget, inventory_from_yosys, resource_status
from replay_module_checks import load_plan
from source_tree import DSC_REVISION, MANIFEST
from verify_frames import digest, write_report

RECIPE = Path(__file__).with_name("ppa")
CTRL, PQR, CORE, FRAME = "dsce_slice_ctrl dsce_pred_quant_recon dsce_top dsce_frame_top".split()
TARGETS = (CTRL, PQR, CORE, FRAME)


def require(ok, message):
    if not ok:
        raise ValueError(message)


def snapshot(config, paths):
    """Bind both simulation stages to the RTL source tree supplied for synthesis."""
    if "campaign" in paths:
        raise ValueError("Private campaign inputs require the private reviewer")
    cal, calibration, model = read_gate(config, paths)
    vfile = paths["verification"] / "verification.json"
    v = read_json(vfile)
    sim = vfile.parent / "simulation/summary.json"
    build = paths["rtl"].with_name("rtl-build.json")
    require(
        v.get("status") == "passed"
        and v.get("stage") == "rtl_verification"
        and v.get("admitted") is True
        and v.get("group") == config["group"],
        "Verification must pass before PPA",
    )
    require(
        build.is_file() and v.get("rtl_build_sha256") == digest(build),
        "Rebuild the frame with build_rtl.py --module-probes and verify it again",
    )
    require(
        v["calibration_sha256"] == digest(cal)
        and v["model"] == model
        and v.get("simulation_sha256") == digest(sim),
        "Changed calibration or simulation record",
    )
    hashes = {k: digest(paths[k]) for k in ("rtl", "catalog", "plan")}
    require(all(v[k + "_sha256"] == value for k, value in hashes.items()), "Changed verification input")
    plan = load_plan(paths["plan"], read_json(paths["catalog"]))
    cases = case_catalog(paths["inputs"])
    selected = [case_evidence(paths["inputs"], cases[r["suite"], r["frame"]]) for r in plan["cases"]]
    require(selected and selected == v["cases"], "Changed verification frames")
    require_distinct_frames(calibration, selected)
    s = read_json(sim)
    require(
        s["sha256"]
        == dict(
            chronon_yaml=model["yaml_sha256"],
            model=model["binary_sha256"],
            rtl=hashes["rtl"],
            catalog=hashes["catalog"],
            module_tests=hashes["plan"],
            source_cases=digest(paths["inputs"] / "cases.json"),
        ),
        "Simulation input mismatch",
    )
    checks = s["checkpoints"]
    require(
        s["passed"] is True
        and v["rtl_cycles"] == s["rtl_cycles"] > 0
        and v["rtl_cases"] == s["rtl_passed"] == s["project_c_passed"] == len(selected)
        and len(s["cases"]) == len(selected)
        and all(x["passed"] is True for x in s["cases"])
        and set(checks) == {x["id"] for x in plan["checks"]}
        and v["checks"] == v["passed_checks"] == len(checks) > 0
        and all(x["passed"] is True for x in checks.values()),
        "Incomplete simulation or CK results",
    )
    b = read_json(build)
    expected = {k: v for k, v in read_json(MANIFEST)["files_sha256"].items() if k.startswith("rtl/")}
    source = paths["dsc_source"]
    require(
        len(expected) == 22
        and read_json(MANIFEST)["dsce_rtl_cmodel_revision"] == DSC_REVISION
        and b["top"] == FRAME
        and b["revision"] == DSC_REVISION
        and b["module_probes"] is True
        and b["binary_sha256"] == hashes["rtl"]
        and b["rtl_files_sha256"] == expected
        and all(digest(source / k) == sha for k, sha in expected.items()),
        "Verilator build and synthesis must use the same 22 pinned RTL inputs",
    )
    clock = digest(source / "constraints/fhd60.sdc")
    require(clock == (RECIPE / "constraint.sha256").read_text().strip(), "Changed FHD60 clock constraint")
    return dict(
        revision=DSC_REVISION,
        verification_sha256=digest(vfile),
        clock_sha256=clock,
        calibration_sha256=digest(cal),
        rtl_sha256=hashes["rtl"],
        build_sha256=digest(build),
        cases=v["rtl_cases"],
        cycles=v["rtl_cycles"],
        checks=v["checks"],
    )


def stamp():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def child_cpu_seconds():
    usage = resource.getrusage(resource.RUSAGE_CHILDREN)
    return usage.ru_utime + usage.ru_stime


def publish(path, record):
    # The read-only report action can run while synthesis is in progress.
    temp = path.with_suffix(".tmp")
    write_report(temp, record)
    temp.replace(path)


def launch(args, directory, env, log):
    """One tool at a time, with an independent disk reserve for the current job."""
    require(shutil.disk_usage(directory).free >= 2**31, "Less than 2 GiB free")
    with subprocess.Popen(
        args,
        cwd=directory,
        env=env,
        stdout=log,
        stderr=subprocess.STDOUT,
        stdin=subprocess.DEVNULL,
        start_new_session=True,
    ) as child:

        def cancelled(*unused):
            raise InterruptedError("PPA interrupted")

        old = signal.signal(signal.SIGTERM, cancelled)
        try:
            while True:
                try:
                    code = child.wait(timeout=3)
                    break
                except subprocess.TimeoutExpired:
                    require(shutil.disk_usage(directory).free >= 2**31, "Disk reserve reached")
            if code:
                raise subprocess.CalledProcessError(code, args)
        finally:
            if child.poll() is None:
                os.killpg(child.pid, signal.SIGTERM)
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(child.pid, signal.SIGKILL)
            signal.signal(signal.SIGTERM, old)


def run_steps(work, paths, record):
    shutil.copytree(RECIPE, work, ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    shutil.copyfile(MANIFEST, work / "source_manifest.json")
    (work / "lib").mkdir()
    for line in (work / "library.hashes").read_text().splitlines():
        lib, expected = line.split()
        shutil.copyfile(paths["ppa_lib"] / Path(lib).name, work / lib)
        require(digest(work / lib) == expected, f"Library mismatch: {lib}")
    env = {
        k: v
        for k, v in os.environ.items()
        if k
        in (
            "PATH",
            "HOME",
            "TMPDIR",
            "TCL_LIBRARY",
            "LANG",
            "LC_ALL",
            "YOSYS_DATDIR",
            "DYLD_LIBRARY_PATH",
            "LD_LIBRARY_PATH",
        )
    }
    env["PATH"] = str(Path(sys.executable).parent) + os.pathsep + os.environ["PATH"]
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["PYTHONNOUSERSITE"] = "1"
    record["tools"] = {
        tool: subprocess.check_output([tool, flag], text=True, env=env, stderr=subprocess.STDOUT).strip()
        for tool, flag in (("yosys", "-V"), ("sta", "-version"))
    }
    progress = work.parent / "progress.json"

    def step(label, script, *args, params=""):
        command = ["bash" if script.endswith(".sh") else sys.executable, script, *map(str, args)]
        row = dict(step=label, started=stamp(), command=command, params=params, status="running")
        record["steps"].append(row)
        publish(progress, record)
        start = time.monotonic()
        wall_start = time.time()
        cpu_start = child_cpu_seconds()
        with (work.parent / "run.log").open("a") as log:
            print(stamp(), label, flush=True, file=log)
            try:
                launch(command, work, dict(env, params=params), log)
                row["status"] = "completed"
            except BaseException:
                row["status"] = "failed"
                raise
            finally:
                row["seconds"] = round(time.monotonic() - start, 3)
                row["wall_seconds"] = round(time.time() - wall_start, 3)
                row["cpu_seconds"] = round(child_cpu_seconds() - cpu_start, 3)
                publish(progress, record)

    step("inputs", "check_inputs.py", paths["dsc_source"])
    for name in TARGETS:
        step(
            f"elaborate/{name}",
            "front.sh",
            name,
            params="-G MAX_HEIGHT=24 -G MAX_WIDTH=512" if name == CORE else "",
        )
    step("elaborate/shell", "front.sh", FRAME, "shell", params="--blackboxed-module dsce_top")
    step("inventory", "memories.py", *TARGETS)
    # Report the storage risk before split_ram.py moves large arrays out of the cell netlist.
    record["resources"] = inventory_from_yosys(
        work / "results" / FRAME / "memories.json", record["storage_budget_bytes"]
    )
    publish(progress, record)
    with (work.parent / "run.log").open("a") as log:
        for message in record["resources"]["messages"]:
            print(stamp(), "resources", message, file=log)
    step("generic/core", "run-coarse.sh", CORE)
    step("state_fields", "fields.py")
    step("memory/core", "split_ram.py", CORE, "reduced.il")
    step("memory/shell", "split_ram.py", "shell")
    step("generic/paired_ops", "pair.sh")
    step("operator_check", "verify_partition.py")
    for name in (CTRL, PQR):
        step(f"map/{name}", "basic.sh", name)
        step(f"sta/{name}", "sta.sh", name, "4000", f"fixed/{name}")
    sanity = work / "fixed/sanity"
    sanity.mkdir()
    (sanity / "mapped.v").symlink_to(f"../{CTRL}/mapped.v")
    step("clock_check", "sta.sh", CTRL, "500", "fixed/sanity")
    step("map/shell", "basic.sh", FRAME, "shell")
    step("connect", "assemble.py")
    step("map/core", "basic.sh", CORE)
    for name in (CORE, FRAME):
        step(f"sta/{name}", "sta.sh", name, "4000", f"fixed/{name}")
    for label, script in (
        ("area_check", "scopes.py"),
        ("metrics", "extract.py"),
        ("pqr_bits", "pqr_bits.py"),
        ("state_trace", "trace_state.py"),
        ("paths", "probes.sh"),
        ("field_check", "check_fields.py"),
    ):
        step(label, script)
    step("recheck_inputs", "check_inputs.py", paths["dsc_source"])


def verdict(work):
    data = read_json(work / "fixed/baseline.json")
    require(
        data["period_ps"] == 4000 and [x["target"] for x in data["rows"]] == list(TARGETS),
        "Missing baseline target or invalid clock",
    )
    top = data["rows"][-1]
    met = all(
        top[m]["worst_slack_ps"] >= 0 and top[m]["tns_ps"] == 0 and top[m]["violating_endpoints"] == 0
        for m in ("max", "min")
    )
    require(not any("2402" in r["warnings"] for r in data["rows"]), "Power propagation did not converge")
    return dict(
        timing_met=met,
        target_MHz=250,
        setup_slack_ns=top["max"]["worst_slack_ps"] / 1000,
        setup_violations=top["max"]["violating_endpoints"],
        hold_violations=top["min"]["violating_endpoints"],
        path=top["max"]["first_path"]["fields"],
        cell_area_um2=top["area_um2"],
        excluded_memory_bits=top["excluded_bits"],
        vectorless_mW=top["vectorless_mW"]["total"],
        metrics_sha256=digest(work / "fixed/baseline.json"),
    )


def checked_resources(work, config, paths, record):
    """Independently check the actual inventory, including for pre-resource PPA runs."""
    top = read_json(work / "fixed/baseline.json")["rows"][-1]
    measured = inventory_from_yosys(work / "results" / FRAME / "memories.json", budget(config), top)

    if "resources" in paths or "calibration" in paths:
        first = resource_status(config, paths)
        if first["status"] != "not_run":
            require(first.get("shape_sha256") == measured["shape_sha256"],
                    "Missing or inconsistent Slang/Yosys storage evidence")
            measured["slang_shapes_matched"] = True
    if "resources" in record:
        saved = record["resources"]
        # The Slang check may be added after the Yosys inventory is first recorded.
        if "slang_shapes_matched" not in saved:
            measured_fields = {k: v for k, v in measured.items() if k != "slang_shapes_matched"}
        else:
            measured_fields = measured
        require(saved == measured_fields, "Changed storage budget or PPA inventory")
    return measured


def elapsed_wall(record):
    # macOS mach_absolute_time pauses during system sleep. Keep both clocks.
    if "wall_seconds" in record:
        return record["wall_seconds"]
    start = datetime.fromisoformat(record["started"])
    return (datetime.fromisoformat(record["ended"]) - start).total_seconds()


def ppa_summary(config, paths):
    """Read existing evidence. Never start EDA tools from the report action."""
    root = paths["ppa"]
    final = root / "summary.json"
    path = final if final.is_file() else root / "progress.json"
    if not path.is_file():
        return {"status": "incomplete" if root.exists() else "not_run"}
    try:
        record = read_json(path)
        require(record["action"] == "ppa", "Invalid PPA record")
        if record["status"] == "completed":
            require(
                path == final and record["inputs"] == snapshot(config, paths),
                "Verification changed since PPA",
            )
            expected = verdict(root / "run")
            require(all(record[k] == v for k, v in expected.items()), "PPA summary differs from metrics")
            resources = checked_resources(root / "run", config, paths, record)
            return {
                **expected,
                "resources": resources,
                "status": "completed",
                "report": str(path),
                "seconds": record["seconds"],
                "wall_seconds": elapsed_wall(record),
                "cpu_seconds": record["cpu_seconds"],
            }
        result = {"status": record["status"], "report": str(path)}
        if "resources" in record:
            result["resources"] = record["resources"]
        if record["steps"]:
            result["last_step"] = record["steps"][-1]["step"]
        if "error" in record:
            result["error"] = record["error"]
        return result
    except (OSError, ValueError, TypeError, KeyError, IndexError) as exc:
        return {"status": "stale", "report": str(path), "error": str(exc)}


def evaluate_ppa(config, paths):
    start = time.monotonic()
    wall_start = time.time()
    cpu_start = child_cpu_seconds()
    out = paths["ppa"]
    record = {"action": "ppa", "started": stamp(), "status": "blocked", "steps": [], "eda_model_calls": 0}
    try:
        require("ppa_lib" in paths, "Missing paths.ppa_lib for the five uncompressed ASAP7 libraries")
        record["storage_budget_bytes"] = budget(config)
        record["inputs"] = snapshot(config, paths)
        out.mkdir(parents=True, exist_ok=False)
        record.update(status="running", report=str(out / "summary.json"))
        run_steps(out / "run", paths, record)
        require(record["inputs"] == snapshot(config, paths), "Verification or inputs changed during PPA")
        record.update(verdict(out / "run"))
        record["resources"] = checked_resources(out / "run", config, paths, record)
        record["status"] = "completed"
    except (
        OSError,
        ValueError,
        TypeError,
        KeyError,
        IndexError,
        subprocess.SubprocessError,
        KeyboardInterrupt,
    ) as exc:
        record["error"] = str(exc)
        if record["status"] == "running":
            record.update(status="error")
    record.update(
        seconds=round(time.monotonic() - start, 3),
        wall_seconds=round(time.time() - wall_start, 3),
        ended=stamp(),
    )
    if "report" in record:
        usage = resource.getrusage(resource.RUSAGE_CHILDREN)
        record["peak_child_rss_bytes"] = usage.ru_maxrss * (1 if platform.system() == "Darwin" else 1024)
        record["cpu_seconds"] = round(child_cpu_seconds() - cpu_start, 3)
        publish(out / "summary.json", record)
        publish(out / "progress.json", record)
    return {k: v for k, v in record.items() if k not in ("steps", "tools")}
