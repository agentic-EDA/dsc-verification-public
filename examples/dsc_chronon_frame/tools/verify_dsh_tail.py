"""Replay the six PAYLOAD-TAIL observations offline using only the Python standard library."""

import argparse
import gzip
import hashlib
import json
import tarfile
from pathlib import Path

from dsc_obligations import MSB, TAIL_PORTS, ensure, observe_words
from frame_checks import decode_c


def verify(folder):
    report = json.loads((folder / "results.json").read_text())
    sample = json.loads(gzip.decompress((folder / "observations.json.gz").read_bytes()))
    stage = report["sample_stage"]
    expected = report["sample"]
    for name, field in (
        ("observations.json.gz", "observations_sha256"),
        ("tail-vectors.tar.gz", "tail_vectors_sha256"),
    ):
        ensure(
            hashlib.sha256((folder / name).read_bytes()).hexdigest() == expected[field],
            f"Different evidence file: {name}",
        )
    if stage == "formal":
        plan_file = folder / "module-tests.json"
        ensure(
            hashlib.sha256(plan_file.read_bytes()).hexdigest() == report["plan_sha256"],
            "Different accepted plan",
        )
        plan = json.loads(plan_file.read_text())
        tail = report["tail_id"]
        checks = {c["id"]: c for c in plan["checks"]}
        ensure(
            expected["checks"]
            == {
                f"{tail}-S{i:02d}": rule
                for i, rule in enumerate(checks[tail]["members"], 1)
            },
            "Different tail checks",
        )
        ensure(
            plan["cases"]
            == [
                {k: frame[k] for k in ("id", "suite", "frame", "ready")}
                for frame in sample["frames"]
            ],
            "Cases do not match the approved plan",
        )
        ensure(
            report["campaign"]["functionality"] == "passed"
            and report["simulation_sha256"] == expected["simulation_sha256"]
            and report["history"][-1]["decision"] == "accept",
            "Formal evidence does not have a passing campaign and independent approval",
        )
    ensure(
        sample["simulation_sha256"] == expected["simulation_sha256"], "Wrong simulation"
    )
    ensure(tuple(sample["ports"]) == TAIL_PORTS, "Wrong port order")
    frames = sample["frames"]
    ensure(
        [f"{c['suite']}/{c['frame']}" for c in frames] == report[stage + "_inputs"],
        "Frame selection changed",
    )
    ensure(len(frames) == 4, "Incomplete frame set")
    cycles = 0
    metrics = {n: [0, 0, 0] for n in range(5)}
    with tarfile.open(folder / "tail-vectors.tar.gz") as archive:
        for c in frames:
            case = c["id"]
            data = archive.extractfile(f"{c['suite']}/frame_{c['frame']}.dsc").read()
            ensure(
                hashlib.sha256(data).hexdigest() == c["project_file_sha256"],
                "Reference mismatch",
            )
            _, payload, sizes = decode_c(data)
            ensure(
                hashlib.sha256(payload).hexdigest()
                == c["chronon_sha256"]
                == c["rtl_sha256"],
                f"Captured payload digest differs: {case}",
            )
            raw = c["samples"]
            cycles += len(raw)
            counts = observe_words(sizes, ((i, *v) for i, v in enumerate(raw)))
            for mid, rule in expected["checks"].items():
                if "oracle" not in rule:
                    ensure(
                        counts[rule.get("remaining", 0)]
                        == expected["tail_observed"]["members"][mid]["cases"][case],
                        f"Different observation: {case}/{mid}",
                    )
            for n, r in counts.items():
                for i, field in enumerate(("triggered", "matched", "low_mask_matches")):
                    metrics[n][i] += r.get(field, 0)
            for item in expected["tail_observed"]["members"].values():
                actual = item["cases"][case]
                if "project_c" in actual:
                    result = actual["project_c"]["payload"]
                    ensure(
                        result["compared"] == len(payload)
                        and result["differences"] == 0,
                        "Payload mismatch",
                    )
                    break
            else:
                raise ValueError("Missing C check")
    ensure(cycles == expected["rtl_cycles"], "Cycle count differs")
    row = expected["tail_observed"]
    ensure(len(row["members"]) == 6, "Incomplete check set")
    kinds = {"pending_end": 0, "oracle": -1}
    seen = set()
    for member_id, check in expected["checks"].items():
        member = row["members"][member_id]
        n = check.get("remaining", kinds.get(next(iter(check))))
        ensure(n in (-1, 0, *MSB) and n not in seen, "Invalid or duplicate check")
        seen.add(n)
        if n == -1:
            ensure(check == {"oracle": ["payload"]}, "Wrong reference")
            hits = matches = len(frames)
        else:
            hits, matches, original = metrics[n]
            if n:
                old = row["original_masks"][str(n)]
                ensure(
                    check["mask"] == MSB[n] and old["expected"] == (1 << n) - 1,
                    "Mask changed",
                )
                ensure(
                    (hits, original) == (old["triggered"], old["matched"]),
                    "Original verdict changed",
                )
            else:
                ensure(check == {"pending_end": 0}, "End condition changed")
        ensure(
            (hits, matches) == (member["triggered"], member["matched"]),
            "Observation count changed",
        )
        ensure(hits and matches == hits and member["passed"], "Check did not pass")
    ensure(len(seen) == 6 and row["passed"], "Missing or failed member")
    ensure(
        row["original_mask_status"] == "mismatch"
        and any(hits != old for n, (hits, _, old) in metrics.items() if n),
        "Legacy conflict lost",
    )
    return {
        "stage": stage,
        "frames": len(frames),
        "cycles": cycles,
        "original_masks": "mismatch",
        "revised_checks": len(seen),
        "revised_ck": 1,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "folder",
        type=Path,
        nargs="?",
        default=Path(__file__).resolve().parents[1] / "evidence/dsh-multi",
    )
    print(json.dumps(verify(parser.parse_args().folder)))
