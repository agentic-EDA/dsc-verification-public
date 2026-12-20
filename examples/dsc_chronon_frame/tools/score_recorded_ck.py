"""Recompute the two DSC checkpoint scores from recorded observations."""

import argparse
import json
from pathlib import Path

from dsc_rewrite_regression import condition_coverage, count, measure


def score(registration, measurements):
    reports = {panel: {"rules": rules} for panel, rules in measurements.items()}
    bindings = {
        (entry["model"], entry["checkpoint_id"]): (entry["panel"], entry["required"])
        for entry in registration
    }
    if len(bindings) != len(registration):
        raise ValueError("Duplicate checkpoint registration")
    results = [measure(reports[panel]["rules"], required) for panel, required in bindings.values()]
    return {"checkpoints": count(results), "conditions": condition_coverage(bindings, reports)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observations", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[1] / "evidence/rewrite-observations.json")
    args = parser.parse_args()
    data = json.loads(args.observations.read_text())
    result = {version: score(registration, data["measurements"])
              for version, registration in data["conditions"].items()}
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
