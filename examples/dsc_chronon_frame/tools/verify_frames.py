"""Build frame evidence from the released cases, the Chronon model and an optional RTL executable."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import struct
import subprocess

from frame_checks import compare_slices, compare_trace, decode_c, differences


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write_report(path, report):
    path.write_text(json.dumps(report, indent=2) + "\n")


def check_frame(host, inputs, output, case, yaml, schedule=None, *, reference_check=True):
    suite, index = case["suite"], case["frame"]
    source = inputs / suite
    for name, sha in case["files_sha256"].items():
        path = source / name
        if digest(path) != sha:
            raise ValueError(f"checksum mismatch: {path}")
    cfg = source / f"cfg_{index}.hex"
    pixels = source / f"pixels_{index}.hex"
    if reference_check:
        reference = source / f"frame_{index}.dsc"
        config_words = cfg.read_text().strip()
        encoded = [int(config_words[i:i+8], 16) for i in range(0, len(config_words), 8)]
        config_native = reference.with_suffix(".dsc.cfgwords")
        if encoded != list(struct.unpack("<106I", config_native.read_bytes())):
            raise ValueError(f"reference configuration mismatch: {cfg}")
        expected_pps, expected_data, expected_chunks = decode_c(reference.read_bytes())
    dest = output / "chronon" / suite / str(index)
    dest.mkdir(parents=True)
    with (dest / "stdout.json").open("w") as log, (dest / "stderr.log").open("w") as err:
        command = [host, "encode-frame", cfg, pixels, dest]
        if yaml:
            command.append(yaml)
        if schedule:
            if not yaml:
                raise ValueError("a custom ready schedule requires an explicit Chronon YAML")
            command.append(schedule)
        subprocess.run(command, stdout=log, stderr=err, check=True)
    measured = json.loads((dest / "stdout.json").read_text())
    edges = measured["cycles"] + 1
    activity = json.loads((dest / "instance-activity.json").read_text())
    padding = measured["chronon_ticks"] - 2 * edges
    if (measured["runtime"] != "Chronon" or not 0 <= padding < measured["chronon_phase_batch"] or
        measured["chronon_frame_evaluations"] != edges or
        measured["chronon_slice_commits"] != [edges, edges] or
        measured["chronon_controller_commits"] != [edges, edges] or
        measured["chronon_units"] != len(activity) or not measured["chronon_channels"]):
        raise ValueError(f"Chronon execution differs from the expected hardware phases: {suite} frame {index}")
    if not reference_check:
        return {"suite": suite, "frame": index, "execution": measured, "instance_activity": activity, "passed": True}
    comparison = {
        "pps": differences((dest / "pps.bin").read_bytes(), expected_pps),
        "payload": differences((dest / "payload.bin").read_bytes(), expected_data),
        "chunks": differences([int(x) for x in (dest / "chunks.txt").read_text().splitlines()],
                              expected_chunks),
    }
    okay = all(row["differences"] == 0 for row in comparison.values())
    print(f"{suite} frame {index}: project C {'PASS' if okay else 'FAIL'}", flush=True)
    return {"suite": suite, "frame": index, "execution": measured, "comparison": comparison, "instance_activity": activity, "passed": okay}


def check_suite(rtl, inputs, output, suite, frames, schedule=None, probes=None):
    dest = output / "verilator" / suite
    dest.mkdir(parents=True)
    with (dest / "stdout.log").open("w") as log, (dest / "stderr.log").open("w") as err:
        command = [rtl, inputs / suite, dest, str(frames)]
        if schedule:
            command.append(schedule)
        if probes:
            if not schedule:
                raise ValueError("module probes require a ready schedule")
            command.append(probes)
        subprocess.run(command, stdout=log, stderr=err, check=True)
    results = []
    for frame in range(frames):
        candidate = output / "chronon" / suite / str(frame)
        top = compare_trace(candidate / "ports.tsv", dest / f"top-ports-{frame}.tsv")
        slices = compare_slices(candidate / "slice-registers.tsv", dest / f"slice-registers-{frame}.tsv")
        okay = top["passed"] and slices["passed"]
        results.append({"suite": suite, "frame": frame, "top": top, "slices": slices, "passed": okay})
        print(f"{suite} frame {frame}: RTL {'PASS' if okay else 'FAIL'}", flush=True)
    return results


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("model", type=Path, help="dsc_frame_chronon executable")
    parser.add_argument("cases", type=Path, help="directory with cases.json")
    parser.add_argument("output", type=Path, help="new results directory")
    parser.add_argument("--rtl", type=Path, help="Vdsce_frame_top executable")
    parser.add_argument("--suite", action="append")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--yaml", type=Path, help="Chronon configuration override")
    args = parser.parse_args()
    model, inputs, dest = args.model.resolve(), args.cases.resolve(), args.output.resolve()
    manifest = json.loads((inputs / "cases.json").read_text())
    known = manifest["suites"]
    suites = list(dict.fromkeys(args.suite or known))
    if set(suites) - known.keys():
        parser.error(f"Available suites: {', '.join(known)}")
    selected = [case for case in manifest["cases"] if case["suite"] in suites]
    dest.mkdir(parents=True)
    model_sha = digest(model)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        functional = [pool.submit(check_frame, model, inputs, dest, case, args.yaml.resolve() if args.yaml else None) for case in selected]
        rows = [task.result() for task in functional]
        okay = all(r["passed"] for r in rows)
        totals = {name: sum(r["instance_activity"][name] for r in rows)
                  for name in rows[0]["instance_activity"]}
        if set(suites) == set(known) and not all(totals.values()):
            okay = False
        write_report(dest / "functional.json", {"passed": okay, "model_sha256": model_sha,
                     "instance_activity": totals, "cases": rows})
        if not okay or not args.rtl:
            return not okay
        if digest(model) != model_sha:
            raise ValueError("Chronon model changed during validation")
        jobs = [pool.submit(check_suite, args.rtl.resolve(), inputs, dest, s, known[s]) for s in suites]
        rows = [row for task in jobs for row in task.result()]
        okay = all(r["passed"] for r in rows)
        write_report(dest / "rtl.json", {
            "passed": okay, "model_sha256": model_sha, "rtl_sha256": digest(args.rtl),
            "top_values": sum(r["top"]["total_checked"] for r in rows),
            "slice_values": sum(r["slices"]["total_checked"] for r in rows), "cases": rows})
        return not okay


if __name__ == "__main__":
    raise SystemExit(main())
