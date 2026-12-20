"""Compare UVM and direct DUT samples on identical inputs, or audit the archived comparison."""
import argparse
import csv
import gzip
import hashlib
import io
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "src"))
from fmagent_verif.common import digest, save
from fmagent_verif.controller_checks import grade
from fmagent_verif.fm_contract import parse_spec
from audit_evidence import frontend_trace, read, require

FRAME = ROOT.parent / "dsc_chronon_frame"
MODULES = ("dsce_slice_ctrl", "dsce_pixel_frontend")


def capture(args, out):
    from validate_reproduction import validate_replay
    out.mkdir(exist_ok=False, parents=True)
    for module, folder in zip(MODULES, (args.controller, args.frontend), strict=True):
        result = validate_replay(folder.resolve(), module)
        ctrl = module == MODULES[0]
        require(result["excluded_ck"] == (["FAULT-DEFAULT", "API-MONITOR-HOLD"] if ctrl else []),
                "only port-based runs can be compared")
        run = folder / "replay"
        direct = args.direct / module
        summary = read(direct / "summary.json")
        require(summary["module"] == module and summary["samples"] == result["samples"]
                and summary["vectors_sha256"] == result["vectors_sha256"]
                and summary["outputs_sha256"] == digest(direct / "actual.json"), "direct input or output changed")
        marker = "TRACE " if ctrl else "TRACE_FRONTEND "
        rows = [json.loads(line[len(marker):]) for line in (run / "ip/sim.log").read_text().splitlines()
                if line.startswith(marker)]
        for sample, actual in zip(rows, read(direct / "actual.json"), strict=True):
            sample["direct"] = actual
        record = {"direct": summary, "validation": result, "samples": rows,
                  "rules": read(folder / "profile/contract.json")["rules"], "bins": read(folder / "summary.json")["bins"]}
        payload = json.dumps(record, separators=(",", ":")).encode()
        (out / (module + ".json.gz")).write_bytes(gzip.compress(payload, mtime=0))


def compare(record, module):
    rows, verified, direct = record["samples"], record["validation"], record["direct"]
    require(verified["module"] == module == direct["module"] and verified["passed"]
            and verified["samples"] == len(rows) == direct["samples"] > 0, "wrong module or length")
    require(verified["vectors_sha256"] == direct["vectors_sha256"], "different stimuli")
    for key, field in (("inputs", "vectors_sha256"), ("direct", "outputs_sha256")):
        data = json.dumps([x[key] for x in rows], indent=2) + "\n"
        require(hashlib.sha256(data.encode()).hexdigest() == direct[field], f"altered {key}")
    for i, row in enumerate(rows):
        require(row["actual"] == row["expected"] == row["direct"], f"{module} sample {i} differs")
    prefix = "controller" if module == MODULES[0] else "frontend"
    spec = ROOT / "cases/specs" / (module + "_spec.md")
    policy = read(ROOT / "cases/module_profiles.json")["profiles"][module]
    require(digest(spec) == verified["spec_sha256"] == policy["native_spec_sha256"], "spec changed")
    require(verified["reference_sha256"] == policy["cmodel_sha256"] and
            verified["rtl_sha256"] == policy["rtl_sha256"] == direct["sources"][module + ".sv"], "source differs")
    require(verified["function"] == policy["model_function"], "wrong function")
    items = parse_spec(spec.read_text(), module)["checkpoints"]
    rules = record["rules"]
    if prefix == "controller":
        report = grade(rows, {"rules": rules, "checkpoints": items})
        require(report["passed"], "controller transitions differ")
        counts = report["hits"]
    else:
        counts = frontend_trace(rows, rules)
    require(len(counts) == verified["target_counts"]["behavior"], "behavior target count changed")
    bins = record["bins"]
    for key, n in counts.items():
        require(n == bins[f"{prefix}.behavior.{key}"] > 0, f"wrong count for {key}")
    require(all(v > 0 for v in bins.values()), "unhit target")
    mapped = set()
    mapping = []
    for ck in items:
        ckid = ck["checkpoint_id"]
        keys = [prefix + ".behavior." + r["bin"] for r in rules if r["checkpoint_id"] == ckid]
        keys.extend(k for k in (prefix + ".api." + ck["ck"], prefix + ".probe." + ck["ck"]) if k in bins)
        require((not keys) == (ck["ck"] in verified["excluded_ck"]), "CK status conflict")
        require(not mapped.intersection(keys), "duplicate target")
        mapped.update(keys)
        mapping.append(dict(module=module, checkpoint_id=ckid, spec_line=ck["line"],
                            status="passed" if keys else "excluded",
                            targets=" | ".join(keys), counts=" | ".join(str(bins[k]) for k in keys),
                            reference=verified["function"] if any(".behavior." in k for k in keys) else ""))
    require(mapped == set(bins) and len(mapped) == verified["targets"], "unassigned target")
    require(len(items) == verified["ck_count"] and
            sum(r["status"] == "passed" for r in mapping) == verified["tested_ck"], "CK count differs")
    return mapping, {"samples": len(rows), "different": 0, "ck": len(items),
                     "passed": verified["tested_ck"], "targets": len(mapped),
                     "behavior_ck": len({r["checkpoint_id"] for r in rules}), "behavior_targets": len(counts)}


def audit(out, write=False):
    revision = read(ROOT / "source-lock.json")["design_cohorts"]
    ref = revision["controller"]["commit"]
    require(ref == revision["frontend"]["commit"], "two RTL revisions")
    base = {"revision": ref, "modules": {}}
    mapped = []
    for module in MODULES:
        with gzip.open(out / (module + ".json.gz"), "rt") as f:
            record = json.load(f)
        rows, summary = compare(record, module)
        if FRAME.is_dir():
            manifest = read(FRAME / "results/source_manifest.json")
            require(manifest["dsce_rtl_cmodel_revision"] == ref, "frame revision differs")
            for name, value in record["direct"]["sources"].items():
                if name.startswith("dsce_"):
                    require(manifest["files_sha256"]["rtl/" + name] == value, "frame RTL differs")
            kind = "controller" if module == MODULES[0] else "frontend"
            require(digest(FRAME / "models" / kind / "module.c") == record["validation"]["reference_sha256"],
                    "reference differs from Chronon module")
        mapped.extend(rows)
        base["modules"][module] = summary
    stream = io.StringIO()
    writer = csv.DictWriter(stream, fieldnames=list(mapped[0]), lineterminator="\n")
    writer.writeheader()
    writer.writerows(mapped)
    if write:
        (out / "ck-map.csv").write_text(stream.getvalue())
        save(out / "comparison.json", base)
    require((out / "ck-map.csv").read_text() == stream.getvalue(), "edited CK mapping")
    require(base == read(out / "comparison.json"), "edited comparison")
    if FRAME.is_dir():
        with (FRAME / "evidence/m4_comparison/checkpoint-results.csv").open() as f:
            ids = {r["checkpoint_id"] for r in mapped}
            common = [(r["arm"], r["checkpoint_id"]) for r in csv.DictReader(f) if r["checkpoint_id"] in ids]
        print("Identical IDs in Kimi/M4 results (labels only):", common)
    print(json.dumps(base, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("controller", "frontend", "direct", "out"):
        parser.add_argument("--" + name, type=Path)
    args = parser.parse_args()
    if any(vars(args).values()) and not all(vars(args).values()):
        parser.error("supply all four folders to capture, or none for offline audit")
    if args.out:
        capture(args, args.out)
    audit(args.out or ROOT / "evidence/ports", write=bool(args.out))
