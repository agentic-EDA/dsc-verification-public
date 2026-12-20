"""Recount the published DSC MiniMax comparison from recorded evidence."""

import argparse
from collections import Counter
import csv
from datetime import datetime, timedelta
import hashlib
import json
from pathlib import Path
from statistics import median

from dsc_check_expression import evaluate, expression


DEFAULT_EVIDENCE = Path(__file__).resolve().parents[1] / "evidence" / "m4_comparison"
TOKEN_FIELDS = ("input_tokens", "output_tokens", "reasoning_tokens", "total_tokens")
CHECK_FLAGS = (
    "L1_candidate", "L2_candidate", "has_plan", "heldout_hit", "pass",
    "original_pass", "revision_pass",
)


def require(condition, label):
    if not condition:
        raise ValueError(f"Evidence mismatch: {label}")


def csv_rows(root, name):
    with (root / name).open(encoding="utf-8", newline="") as source:
        return list(csv.DictReader(source))


def verify_hashes(root):
    records = (root / "SHA256SUMS").read_text().splitlines()
    actual_names = {p.name for p in root.iterdir() if p.suffix in {".csv", ".json"}}
    manifest = dict(line.split("  ", 1)[::-1] for line in records)
    require(set(manifest) == actual_names and len(manifest) == len(records), "manifest files")
    for name, expected in manifest.items():
        digest = hashlib.sha256((root / name).read_bytes()).hexdigest()
        require(digest == expected, name)


def summarize_usage(rows):
    observed = [row for row in rows if row["total_tokens"]]
    for row in observed:
        require(int(row["total_tokens"]) == int(row["input_tokens"]) + int(row["output_tokens"]),
                "input + output tokens")
    seconds = [float(row["seconds"]) for row in rows]
    return {
        "calls": len(rows),
        "with_usage": len(observed),
        **{key: sum(int(row[key] or 0) for row in observed) for key in TOKEN_FIELDS},
        "sum_seconds": round(sum(seconds), 2),
        "median_seconds": round(median(seconds), 2),
    }


def verify_usage(actual, expected, label):
    for key, value in actual.items():
        require(abs(value - (expected[key] or 0)) <= (0.01 if key.endswith("seconds") else 0),
                f"{label} {key}")


def verify_review(root):
    summary = json.loads((root / "review-summary.json").read_text())
    rows = csv_rows(root, "review-decisions.csv")
    packets = csv_rows(root, "review-packets.csv")
    require(len(packets) == summary["packets"]["reviewed"], "review packets")
    require(len({(r["packet"], r["row"]) for r in rows}) == len(rows), "unique review rows")
    patch = next(row for row in rows if row["kind"] == "model_patch")
    require(all(patch[k] == value for k, value in summary["model_patch_review"].items()),
            "Chronon patch review")
    checks = [row for row in rows if row["kind"] != "model_patch"]
    checkpoint_ids = {row["checkpoint"] for row in checks}
    require(len(checks) == summary["completed_ck_review_rows"], "reviewed drafts")
    require(len(checkpoint_ids) == summary["distinct_ck_ids_in_packets"], "distinct reviewed CKs")
    require(len({ck.split(":")[0] for ck in checkpoint_ids}) == summary["modules"], "reviewed modules")
    categories = {
        (True, True): "both_accept", (True, False): "flash_only_accept",
        (False, True): "m4_only_accept", (False, False): "both_return",
    }
    paired = Counter(categories[row["flash_verdict"] == "MATCHES", row["m4_verdict"] == "MATCHES"]
                     for row in checks if row["flash_verdict"] and row["m4_verdict"])
    require(all(paired[k] == summary["comparisons"][k] for k in categories.values()),
            "paired review verdicts")
    linked = csv_rows(root, "previous-simulation.csv")
    eligible = {row["checkpoint"] for row in linked if row["m4_verdict"] == "MATCHES"}
    accepted = sum(row["m4_verdict"] == "MATCHES" for row in linked)
    pending = {row["checkpoint"] for row in linked} - eligible
    require(len(eligible) == summary["carry_eligible_original_ck_ids"], "CKs with same-version evidence")
    require(accepted == summary["carry_eligible_review_versions"], "versions with linked evidence")
    require(len(pending) == summary["historically_accepted_with_all_versions_pending_or_returned"],
            "tested CKs without matching M4 approval")
    all_m4 = csv_rows(root, "m4-review-requests.csv")
    comparison = [row for row in all_m4 if row["scope"] == "comparison"]
    completed = [row for row in comparison if row["finish_reason"] == "stop"]
    require({r["packet"] for r in completed} == {r["number"] for r in packets}
            and len(completed) == len(packets), "usable M4 response per packet")
    historical = csv_rows(root, "flash-review-requests.csv")
    require({r["packet"] for r in historical} == {r["number"] for r in packets}, "historical Flash packets")
    scopes = {
        "m4_comparison_usage": comparison, "m4_usable_responses_usage": completed,
        "deepseek_historical_usage": historical,
        "m4_smoke_usage": [row for row in all_m4 if row["scope"] == "integrated_smoke"],
        "m4_preflight_usage": [row for row in all_m4 if row["scope"] == "connection_check"],
    }
    for label, records in scopes.items():
        expected = summary[label]
        actual = summarize_usage(records)
        verify_usage(actual, {**expected, "calls": expected["requests"], "with_usage": expected["reported_usage"],
                              "sum_seconds": expected["request_seconds_sum"],
                              "median_seconds": expected["request_seconds_median"]}, label)
    started = [datetime.fromisoformat(row["started_utc"]) for row in comparison]
    finished = [t + timedelta(seconds=float(row["seconds"])) for t, row in zip(started, comparison)]
    elapsed = (max(finished) - min(started)).total_seconds()
    require(abs(elapsed - summary["m4_comparison_usage"]["elapsed_seconds_first_request_to_last_response"]) < 0.02,
            "M4 review elapsed wall time")
    return {"packets": len(packets), "drafts": len(checks), "paired": dict(paired),
            "reviewed_original_ck": len(checkpoint_ids), "m4_comparison": summarize_usage(comparison),
            "flash_comparison": summarize_usage(historical)}


def checkpoint_counts(rows):
    by_module = {x["module"] for x in rows}
    return {
        "CK": len(rows), "modules": len(by_module),
        "FG": len({(row["module"], row["fg"]) for row in rows}),
        "FC": len({(row["module"], row["fg"], row["fc"]) for row in rows}),
        **{key: sum(row[key] in {"True", "1"} for row in rows) for key in CHECK_FLAGS},
    }


def verify_generation(root):
    summary = json.loads((root / "generation-summary.json").read_text())
    checkpoints = csv_rows(root, "checkpoint-results.csv")
    fixed = csv_rows(root, "fixed-checkpoint-results.csv")
    modules = csv_rows(root, "modules.csv")
    observations = csv_rows(root, "observations.csv")
    identities = {(r["arm"], r["checkpoint_id"]): r for r in observations}
    require(len(identities) == len(checkpoints) == len(observations), "held-out CK identities")
    for row in checkpoints:
        obs = identities[row["arm"], row["checkpoint_id"]]
        if row["pass"] == "True":
            panel_ok = (row["panel_status"] == "VERIFIED_BOUND_SCOPE" and int(obs["panel_hits"] or 0) > 0
                        and obs["panel_violations"] == obs["panel_missing"] == "0")
            direct_ok = (obs["direct_status"] == "checks_passed" and int(obs["direct_checks"]) > 0
                         and obs["direct_failures"] == obs["direct_untriggered"] == "0")
            require(panel_ok or direct_ok, row["checkpoint_id"])
            require((row["original_pass"] == "True") != (row["revision_pass"] == "True"),
                    "exclusive pass categories")
    prompt_modules = {r["module"] for r in csv_rows(root, "fixed-checkpoint-prompts.csv")}
    pairs = {}
    for arm in ("kimi", "m4"):
        regular = [r for r in checkpoints if r["arm"] == arm]
        fixed_rows = [r for r in fixed if r["arm"] == arm]
        require({r["module"] for r in fixed_rows} == prompt_modules, "fixed CK prompt modules")
        require(len(fixed_rows) == len(prompt_modules) == 18, "fixed CK request count")
        pairs[arm] = {r["checkpoint_id"] for r in fixed_rows}
        for rows, expected in ((regular, summary["results"][arm]), (fixed_rows, summary["fixed_ck"][arm])):
            counts = checkpoint_counts(rows)
            require(all(counts[k] == expected[k] for k in counts), f"{arm} CK counts")
            require(Counter(r["outcome"] for r in rows) == expected["effective_outcomes"],
                    f"{arm} CK outcomes")
        for row in (r for r in modules if r["arm"] == arm):
            counted = checkpoint_counts([r for r in regular if r["module"] == row["module"]])
            require(all(counted[k] == int(v) for k, v in row.items() if k in counted),
                    f"{arm} {row['module']} module counts")
    require(pairs["kimi"] == pairs["m4"], "same fixed checkpoint identities")
    kimi = {tuple(x) for x in summary["results"]["kimi"]["approved_conditions"]}
    m4 = {tuple(x) for x in summary["results"]["m4"]["approved_conditions"]}
    overlap = summary["approval_overlap"]
    for k, v in (("both", kimi & m4), ("kimi_only", kimi - m4), ("m4_only", m4 - kimi)):
        require(v == {tuple(row) for row in overlap[k]}, f"approved conditions {k}")
    calls = csv_rows(root, "api-requests.csv")
    for phase, expected in summary["usage"].items():
        arm, stage, role = phase.split("/")
        rows = [r for r in calls if (r["arm"], r["phase"], r["role"]) == (arm, stage, role)]
        require(sum(row["after_feedback"] == "True" for row in rows) == expected["calls_after_feedback"],
                f"{phase} feedback calls")
        verify_usage(summarize_usage(rows), expected, phase)
    for arm in ("kimi", "m4"):
        for role in ("author", "reviewer"):
            rows = [r for r in calls if r["arm"] == arm and r["role"] == role and r["phase"] != "fixed_ck"]
            key = "author_usage" if role == "author" else "review_usage"
            verify_usage(summarize_usage(rows), summary["primary"][arm][key], f"{arm} {role} total")
    return {arm: {
        **checkpoint_counts([r for r in checkpoints if r["arm"] == arm]),
        "primary_author_tokens": summary["primary"][arm]["author_usage"]["total_tokens"],
        "fixed_author_tokens": summary["usage"][f"{arm}/fixed_ck/author"]["total_tokens"],
        "test_phase_elapsed_seconds": summary["primary"][arm]["test_phase_elapsed_seconds"],
    } for arm in ("kimi", "m4")}


def verify_cases(root):
    cases = json.loads((root / "measured-cases.json").read_text())
    baseline = cases["baseline"]
    cal, first, remaining = (baseline[k] for k in ("calibration", "initial_rtl", "normal_input_rtl"))
    require(cal["status"] == first["status"] == "passed" and cal["cases"] == 3 and not cal["failures"],
            "whole-frame calibration and admission")
    require(remaining["counts"] == {"MATCH": remaining["qualified_cases"]}, "whole-frame held-out outcomes")
    require(first["model"]["binary_sha256"] == remaining["binary_sha256"]["model"]
            and first["model"]["yaml_sha256"] == remaining["binary_sha256"]["yaml"]
            and first["rtl_sha256"] == remaining["binary_sha256"]["rtl"], "same simulation artifacts")
    cycles = first["rtl_cycles"] + remaining["matched_cycles"]
    require(cycles == 440225 and first["rtl_cases"] + remaining["qualified_cases"] == 12,
            "whole-frame held-out cycles and cases")
    examples = {}
    for name in ("m4_reviewer_bank_full", "m4_author_read_ports", "kimi_author_read_ports"):
        case = cases[name]
        rules = {row["name"]: row for row in case["checks"]}
        hits = Counter()
        for item in case["heldout"]:
            sample = item["sample"]
            rule = rules[item["check"]]
            for label in ("when", "expect"):
                require(evaluate(expression(rule[label], sample.keys()), sample), f"{name} witness {label}")
            require(item["hits"] > 0 and item["failures"] == 0, f"{name} measured check")
            hits[item["engine"]] += item["hits"]
        require(set(hits) == {"chronon", "rtl"} and hits["chronon"] == hits["rtl"], name)
        examples[name] = dict(hits)
    return {"calibration_frames": cal["cases"], "rtl_frames": 12, "rtl_cycles": cycles, "witness_hits": examples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--evidence", type=Path, default=DEFAULT_EVIDENCE)
    root = parser.parse_args().evidence
    verify_hashes(root)
    result = {
        "independent_review": verify_review(root),
        "generation_and_revision": verify_generation(root),
        "measured_cases": verify_cases(root),
    }
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
