"""Recompute archived checks and Token totals without tools, credentials or simulation."""
import gzip
import hashlib
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "src"))
from fmagent_verif.controller_checks import expression, grade
from fmagent_verif.fm_contract import parse_spec


def read(path):
    return json.loads(path.read_text())


def require(condition, message):
    if not condition:
        raise ValueError(message)


def usage_totals(events):
    result = {}
    for event in events:
        for key, count in event["usage"].items():
            result[key] = result.get(key, 0) + count
    require(result.get("totalTokens") == sum(result.get(key, 0) for key in (
        "inputTokens", "outputTokens", "cacheReadTokens", "cacheWriteTokens"
    )), "usage fields do not add up")
    return result


def frontend_trace(trace, rules):
    counts = {rule["bin"]: 0 for rule in rules}
    fields = "bpc cv r g b p3 co cg midpoint co_odd cg_odd midpoint_even y u v lane3".split()
    bias = {}
    for i, sample in enumerate(trace):
        bpc, convert, r, g, b, p3 = sample["inputs"]
        co = r - b
        midpoint = b + co // 2
        cg = g - midpoint
        y = midpoint + cg // 2
        if bpc == 16:
            u = min(65535, (co + 1) // 2 + 32768)
            v = min(65535, (cg + 1) // 2 + 32768)
        else:
            u, v = co + (1 << bpc), cg + (1 << bpc)
        wanted = [value & 0xffffffff for value in (y, u, v, p3)] if convert else [r, g, b, p3]
        require(sample["index"] == i and sample["actual"] == sample["expected"] == wanted,
                f"frontend sample {i} differs")
        signed = [value if value < 0x80000000 else value - 0x100000000 for value in wanted]
        env = dict(zip(fields, [bpc, convert, r, g, b, p3, co, cg, midpoint,
                               co & 1, cg & 1, int((r + b) % 2 == 0), *signed], strict=True))
        for rule in rules:
            counts[rule["bin"]] += bool(expression(rule["when"], env, allowed_names=set(fields)))
        if bpc in (8, 9) and convert == 1 and (r, g, b, p3) == (101, 200, 50, 37):
            bias[bpc] = wanted[1] - co
    require(bias == {8: 256, 9: 512}, "adjacent-depth bias comparison missing")
    return counts


def main():
    for module in ("dsce_slice_ctrl", "dsce_pixel_frontend"):
        folder = ROOT / "evidence" / module
        contract = read(folder / "contract.json")
        spec = ROOT / "cases/specs" / (module + "_spec.md")
        policy = read(ROOT / "cases/module_profiles.json")["profiles"][module]
        require(hashlib.sha256(spec.read_bytes()).hexdigest() == policy["native_spec_sha256"], "spec hash changed")
        checkpoints = parse_spec(spec.read_text(), module)["checkpoints"]
        require(len(checkpoints) == policy["reviewed_checkpoints"], "CK count changed")
        with gzip.open(folder / "trace.json.gz", "rt", encoding="utf-8") as stream:
            trace = json.load(stream)
        progress = read(folder / "progress.json")
        final = progress[-1]
        require(len(trace) == final["cycles"], "trace sample count changed")
        require(progress[0]["functional_pct"] < 100 and final["functional_pct"] == 100, "incomplete closure")
        for iteration in progress:
            bins = iteration["bins"]
            require(set(bins) == set(contract["targets"]), "target set differs")
            require(100 * sum(value > 0 for value in bins.values()) / len(bins) == iteration["functional_pct"],
                    "coverage progress differs")
        if module == "dsce_slice_ctrl":
            result = grade(trace, contract)
            require(result["passed"], "controller CK replay failed")
            hits = result["hits"]
        else:
            hits = frontend_trace(trace, contract["rules"])
        require(all(final["bins"]["controller.behavior." + key if module == "dsce_slice_ctrl"
                                 else "frontend.behavior." + key] == value for key, value in hits.items()),
                "coverage counters differ from archived trace")
        events = read(folder / "usage-events.json")
        totals = usage_totals([event for call in events for event in call["events"]])
        require(totals == read(folder / "usage.json")["totals"], "usage summary differs from raw usage events")
        require(all(final["bins"].values()), "uncovered final target")
        print(f"{module}: {len(checkpoints)} CK, {len(final['bins'])} targets, {len(trace)} samples, "
              f"{totals['totalTokens']:,} loop tokens")
    native = read(ROOT / "evidence/controller-generation-usage.json")
    controller_tokens = (
        usage_totals(native["generate_domain_context"]["events"])["totalTokens"]
        + usage_totals(native["spec_generation"]["events"])["totalTokens"]
        + native["single_ck"]["usage"]["totals"]["totalTokens"]
        + read(ROOT / "evidence/dsce_slice_ctrl/usage.json")["totals"]["totalTokens"]
    )
    require(controller_tokens == 937373, "controller aggregate token total differs")
    print(f"controller recorded generation and loops: {controller_tokens:,} tokens")
    print("PASS: archived cycle/sample checks and raw Token records recomputed")
    print("Event-probe, API, binary and VCD claims are archived receipts; run replay to regenerate them.")


if __name__ == "__main__":
    main()
