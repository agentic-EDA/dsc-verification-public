"""Recheck the accepted bank-release predicates against the recorded normal inputs."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from dsc_storage_ck import observe


def main():
    evidence = Path(__file__).resolve().parents[1] / "evidence"
    archive = evidence / "bank-release"
    manifest = json.loads((archive / "manifest.json").read_text())
    audit = json.loads((evidence / "m4-audit-width-followup.json").read_text())["checkpoint_audit"]
    holdout = audit["holdout"]
    checkpoint = audit["checkpoint_id"]
    plans = {checkpoint: audit["approved_plan"]["items"][0]["checks"]}
    if manifest["freeze"] != holdout["freeze"]:
        raise ValueError("The published trajectories use a different frozen model.")

    with TemporaryDirectory(prefix="dsc-bank-recheck-") as tmp:
        measured = observe(manifest["runs"], archive, plans, report=Path(tmp) / "measurements.json")

    counts = [
        {key: row[key] for key in ("check", "engine", "hits", "failures")}
        for row in measured["findings"][checkpoint]
    ]
    if (measured["runs"] != holdout["cases"]
            or measured["observed_storage_samples"] != holdout["cycles_per_engine"]
            or counts != holdout["checks"]):
        raise ValueError("The recorded bank-release verdict does not reproduce.")
    print(json.dumps({
        "checkpoint": checkpoint,
        "cases": measured["runs"],
        "cycles_per_engine": measured["observed_storage_samples"],
        "checks": counts,
    }, indent=2))


if __name__ == "__main__":
    main()
