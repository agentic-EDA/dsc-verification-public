"""Calibrate a Chronon build, then verify a separate DSC test plan through a mandatory gate."""

import argparse
import json
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import redirect_stdout
from datetime import UTC, datetime
from pathlib import Path

from dsc_resources import preflight, resource_status
from replay_module_checks import checkpoint_failures, evaluate, load_plan
from verify_frames import check_frame, digest, write_report


def read_json(path):
    return json.loads(path.read_text())


def model_identity(model, yaml):
    return {"binary_sha256": digest(model), "yaml_sha256": digest(yaml)}


def case_catalog(inputs):
    manifest = read_json(inputs / "cases.json")
    cases = {(row["suite"], row["frame"]): row for row in manifest["cases"]}
    if len(cases) != len(manifest["cases"]):
        raise ValueError("duplicate cases in cases.json")
    return cases


def case_evidence(inputs, row):
    suite, frame = row["suite"], row["frame"]
    names = (f"cfg_{frame}.hex", f"pixels_{frame}.hex", f"frame_{frame}.dsc", f"frame_{frame}.dsc.cfgwords")
    files = {name: digest(inputs / suite / name) for name in names}
    if files != row["files_sha256"]:
        raise ValueError(f"case contents do not match the manifest: {suite}/{frame}")
    return {"suite": suite, "frame": frame, "files_sha256": files,
            "stimulus_sha256": [files[name] for name in names[:2]]}


def select_calibration(inputs, selection):
    pairs = [(row["suite"], row["frame"]) for row in selection]
    if not pairs or len(set(pairs)) != len(pairs):
        raise ValueError("calibration requires a nonempty selection of distinct frames")
    catalog = case_catalog(inputs)
    return [catalog[pair] for pair in pairs]


def emit_resource_warning(storage):
    if storage.get("capacity_warning"):
        print("SRAM_CAPACITY_WARNING " + " ".join(storage["messages"]), file=sys.stderr, flush=True)


def calibrate(config, paths, jobs, *, storage=None):
    start = time.monotonic()
    check_storage = "dsc_source" in paths or "resources" in paths or "storage_budget_bytes" in config
    resources = storage if storage is not None else (preflight(config, paths) if check_storage else None)
    if resources and storage is None:
        emit_resource_warning(resources)
    output = paths["calibration"]
    output.mkdir(parents=True)
    report = output / "calibration.json"
    model, yaml, inputs = (paths[key] for key in ("model", "yaml", "calibration_inputs"))
    record = {"stage": "calibration", "passed": False,
              "created_utc": datetime.now(UTC).isoformat(timespec="seconds")}
    try:
        model_id = model_identity(model, yaml)
        rows = select_calibration(inputs, config["calibration_cases"])
        evidence = [case_evidence(inputs, row) for row in rows]

        def run(row):
            try:
                return check_frame(model, inputs, output, row, yaml)
            except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
                return {"suite": row["suite"], "frame": row["frame"], "passed": False, "error": str(error)}

        with ThreadPoolExecutor(max_workers=jobs) as pool:
            results = list(pool.map(run, rows))
        record.update(model=model_id, inputs=str(inputs), selection=evidence, cases=results)
        if model_identity(model, yaml) != model_id or evidence != [case_evidence(inputs, row) for row in rows]:
            raise ValueError("calibration inputs or Chronon version changed during execution")
        record["passed"] = all(row["passed"] for row in results)
    except (OSError, ValueError, TypeError, KeyError) as error:
        record["error"] = str(error)
    record["seconds"] = round(time.monotonic() - start, 3)
    if resources:
        record["resources"] = resources
    write_report(report, record)
    failures = [{"suite": row["suite"], "frame": row["frame"],
                 "error": row.get("error"), "comparison": row.get("comparison")}
                for row in record.get("cases", []) if not row["passed"]]
    return {"action": "calibrate", "status": "passed" if record["passed"] else "failed",
            **({"resources": resources} if resources else {}),
            "cases": len(record.get("cases", [])), "failures": failures, "error": record.get("error"),
            "report": str(report), "seconds": record["seconds"]}


def read_gate(config, paths):
    report = paths["calibration"] / "calibration.json"
    raw = report.read_bytes()
    record = json.loads(raw)
    if record["stage"] != "calibration" or record["passed"] is not True or not record["cases"]:
        raise ValueError("Chronon calibration has not passed")
    identity = model_identity(paths["model"], paths["yaml"])
    if record["model"] != identity:
        raise ValueError("the Chronon binary or YAML differs from the calibrated version")
    calibration_rows = select_calibration(paths["calibration_inputs"], config["calibration_cases"])
    calibration = [case_evidence(paths["calibration_inputs"], row) for row in calibration_rows]
    if record["selection"] != calibration or len(record["cases"]) != len(calibration):
        raise ValueError("the calibration corpus differs from the passing record")
    for result, source in zip(record["cases"], calibration, strict=True):
        if ((result["suite"], result["frame"]) != (source["suite"], source["frame"]) or
                result["passed"] is not True or set(result["comparison"]) != {"pps", "payload", "chunks"} or
                any(value["differences"] != 0 for value in result["comparison"].values())):
            raise ValueError("a calibration frame lacks a passing project C comparison")
    return report, record, identity


def require_distinct_frames(calibration, cases):
    calibrated_stimuli = {tuple(row["stimulus_sha256"]) for row in calibration["selection"]}
    calibrated_labels = {(row["suite"], row["frame"]) for row in calibration["selection"]}
    if any(tuple(row["stimulus_sha256"]) in calibrated_stimuli or
           (row["suite"], row["frame"]) in calibrated_labels for row in cases):
        raise ValueError("verification frames overlap with the calibration cohort")


def verify(config, paths, jobs):
    if "campaign" in paths: raise ValueError("Private campaign inputs require the private reviewer")
    start = time.monotonic()
    output = paths["verification"]
    output.mkdir(parents=True)
    report = output / "verification.json"
    gate_record = {"stage": "rtl_verification", "status": "blocked", "admitted": False, "rtl_cases": 0,
                   "group": config["group"], "report": str(report)}
    try:
        calibration_path, calibration, identity = read_gate(config, paths)
        suite = case_catalog(paths["inputs"])
        catalog = read_json(paths["catalog"])
        # Catalog format matches the existing UCAgent replay entry point.
        plan = load_plan(paths["plan"], catalog)
        cases = [case_evidence(paths["inputs"], suite[(row["suite"], row["frame"])]) for row in plan["cases"]]
        require_distinct_frames(calibration, cases)
        gate_record.update(admitted=True, status="running", model=identity, cases=cases,
                           calibration=str(calibration_path), calibration_sha256=digest(calibration_path),
                           rtl_sha256=digest(paths["rtl"]), plan_sha256=digest(paths["plan"]),
                           catalog_sha256=digest(paths["catalog"]))
        build = paths["rtl"].with_name("rtl-build.json")
        if build.is_file():
            gate_record["rtl_build_sha256"] = digest(build)
        write_report(output / "admission.json", gate_record)
        result = evaluate(*(paths[key] for key in ("model", "rtl", "yaml", "inputs", "catalog", "plan")),
                          output / "simulation", jobs)
        failures = checkpoint_failures(plan, result, catalog, output / "simulation")
        gate_record.update(status="passed" if result["passed"] else "failed",
                           project_c_cases=result["project_c_passed"], rtl_cases=result["rtl_passed"],
                           rtl_cycles=result["rtl_cycles"], checks=len(result["checkpoints"]),
                           passed_checks=len(result["checkpoints"]) - len(failures),
                           simulation=str(output / "simulation" / "summary.json"))
        gate_record["simulation_sha256"] = digest(output / "simulation" / "summary.json")
        if failures:
            write_report(output / "checkpoint-feedback.json", {"failed_CKs": failures})
            gate_record["feedback"] = str(output / "checkpoint-feedback.json")
        if (model_identity(paths["model"], paths["yaml"]) != identity or
                ("rtl_build_sha256" in gate_record and digest(build) != gate_record["rtl_build_sha256"]) or
                any(digest(paths[key]) != gate_record[field] for key, field in
                    (("rtl", "rtl_sha256"), ("plan", "plan_sha256"), ("catalog", "catalog_sha256"))) or
                digest(calibration_path) != gate_record["calibration_sha256"] or
                any(case_evidence(paths["inputs"], row) != row for row in cases)):
            raise ValueError("a verification input or the calibration record changed during execution")
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError) as error:
        gate_record.update(status="failed" if gate_record["admitted"] else "blocked", error=str(error))
    gate_record["seconds"] = round(time.monotonic() - start, 3)
    write_report(report, gate_record)
    result = {"action": "verify", **{key: value for key, value in gate_record.items() if key != "cases"}}
    if "resources" in paths or "dsc_source" in paths:
        result["resources"] = resource_status(config, paths)
    return result


def summary(paths, checkpoint=None, config=None):
    output = {"action": "report", "status": "reported"}
    for stage in ("calibration", "verification"):
        if stage not in paths:
            continue
        path = paths[stage] / f"{stage}.json"
        if path.is_file():
            record = read_json(path)
            output[stage] = {key: record[key] for key in
                             ("status", "passed", "model", "rtl_cases", "rtl_cycles",
                              "checks", "passed_checks", "seconds", "error", "feedback") if key in record}
            output[stage]["report"] = str(path)
    if config is not None and ("resources" in paths or "calibration" in paths):
        output["resources"] = resource_status(config, paths)
    if "ppa" in paths and config is not None:
        from dsc_ppa import ppa_summary
        output["ppa"] = ppa_summary(config, paths)
        if output.get("resources", {}).get("status", "not_run") == "not_run" and "resources" in output["ppa"]:
            output["resources"] = output["ppa"]["resources"]
    if config is not None and ("pipeline" in paths or "verification" in paths):
        from dsc_pipeline import latest
        last = latest(config, paths)
        if last:
            output["pipeline"] = last
    if "campaign" in paths: raise ValueError("Private campaign inputs require the private reviewer")
    online_report = paths["online"] / "online.json" if "online" in paths else None
    if online_report and online_report.is_file():
        online_result = read_json(online_report)
        output["online"] = {"status": online_result["status"], "report": str(online_report),
                            "groups": [{key: data[key] for key in ("group", "reason", "plan", "feedback",
                                                                  "rtl_cases", "checks", "passed_checks") if key in data}
                                       for data in online_result["groups"]]}
    hybrid_report = paths["hybrid"] / "hybrid.json" if "hybrid" in paths else None
    if hybrid_report and hybrid_report.is_file():
        result = read_json(hybrid_report)
        output["hybrid"] = {key: result[key] for key in
                            ("status", "report", "baseline", "coverage", "added_points", "error") if key in result}
    comparison_report = paths["gap_compare"] / "comparison.json" if "gap_compare" in paths else None
    if comparison_report and comparison_report.is_file():
        result = read_json(comparison_report)
        output["hybrid_comparison"] = {key: result[key] for key in ("status", "report", "error") if key in result}
        output["hybrid_comparison"]["functional"] = {
            arm: values["combined"]["functional"] for arm, values in result.get("arms", {}).items()
        }
    if checkpoint:
        feedback = output.get("verification", {}).get("feedback")
        candidates = [feedback] if feedback else []
        candidates.extend(row["feedback"] for row in output.get("online", {}).get("groups", [])
                          if row.get("feedback"))
        for candidate in candidates:
            match = read_json(Path(candidate)).get("failed_CKs", {}).get(checkpoint)
            if match:
                output["checkpoint"] = match
                break
        if not output.get("checkpoint"):
            output.update(status="missing", error=f"no failure evidence for {checkpoint}")
    return output


def outcome_code(result):
    """The same exit codes apply to direct calls and scoped DSH sessions."""
    action = result["action"]
    if action in ("pipeline", "campaign") and result["status"] == "completed":
        return {"passed": 0, "failed": 3, "undetermined": 4}[result["assessment"]["verdict"]]
    if action == "resources" and result.get("budget_status") == "exceeded":
        return 3
    return {"completed": 0, "passed": 0, "reported": 0, "blocked": 2, "missing": 2}.get(result["status"], 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("pipeline", "resources", "calibrate", "verify", "report", "ppa"))
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--checkpoint", help="show the evidence of one failed CK")
    args = parser.parse_args()
    if args.checkpoint and args.action != "report":
        parser.error("--checkpoint is only valid for report")
    try:
        config_path = args.config.resolve()
        config = read_json(config_path)
        raw_paths = config["paths"]
        if "campaign" in raw_paths: parser.error("Use a saved plan with this offline runner")
        paths = {key: (config_path.parent / value).resolve() for key, value in raw_paths.items()}
        if "inputs" in paths:
            paths.setdefault("calibration_inputs", paths["inputs"])
        jobs = config.get("jobs", 2)
        if type(jobs) is not int or jobs <= 0:
            raise ValueError("jobs must be a positive integer")
        # Keep stdout machine-readable for both the Pi UI and scripts.
        with redirect_stdout(sys.stderr):
            if args.action == "pipeline":
                from dsc_pipeline import pipeline
                result = pipeline(config, paths, jobs)
            elif args.action == "resources":
                result = {"action": "resources", **preflight(config, paths)}
            elif args.action == "report":
                result = summary(paths, args.checkpoint, config)
            elif args.action == "ppa":
                from dsc_ppa import evaluate_ppa
                result = evaluate_ppa(config, paths)
            else:
                result = (calibrate if args.action == "calibrate" else verify)(config, paths, jobs)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, RuntimeError) as error:
        result = {"action": args.action, "status": "error", "error": str(error)}
    storage = result if args.action == "resources" else result.get("resources", {})
    if args.action not in ("calibrate", "pipeline"):
        emit_resource_warning(storage)
    print(json.dumps(result, ensure_ascii=False))
    return outcome_code(result)


if __name__ == "__main__":
    raise SystemExit(main())
