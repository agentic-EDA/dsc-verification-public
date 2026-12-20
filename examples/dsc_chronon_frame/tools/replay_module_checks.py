"""Execute module CKs on Verilator port probes, with the shared Chronon/C/RTL frame gates."""

import argparse
import json
import operator
import shutil
import subprocess
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from functools import partial
from pathlib import Path

from dsc_obligations import (
    TAIL_PORTS,
    aggregate,
    expand,
    observe_tail,
    validate_members,
)
from replay_ucagent import CASE_ID, CK_ID, materialize_case, validate_ready
from verify_frames import check_frame, check_suite, digest, write_report

OPS = {"eq": operator.eq, "ne": operator.ne, "lt": operator.lt, "le": operator.le,
       "gt": operator.gt, "ge": operator.ge}


def need(condition, message):
    if not condition:
        raise ValueError(message)


def load_plan(path, catalog):
    doc = json.loads(path.read_text())
    need(isinstance(doc, dict) and set(doc) == {"strategy", "cases", "checks"},
         "Expected keys: strategy, cases, checks.")
    need(isinstance(doc["strategy"], str) and doc["strategy"].strip(), "Write a nonempty test strategy.")
    cases, checks = doc["cases"], doc["checks"]
    need(isinstance(cases, list) and 2 <= len(cases) <= (4 if "fm_claims" in catalog else 3), "Invalid number of cases.")
    names = set()
    for case in cases:
        need(isinstance(case, dict) and set(case) == {"id", "suite", "frame", "ready"},
             "Each case needs id, suite, frame and ready.")
        name, suite, frame = case["id"], case["suite"], case["frame"]
        need(isinstance(name, str) and CASE_ID.fullmatch(name) and name not in names, "Invalid or duplicate case ID.")
        need(isinstance(suite, str) and suite in catalog["fixtures"] and type(frame) is int and
             frame in catalog["fixtures"][suite][1], f"{name}: choose a listed frame.")
        names.add(name)
        validate_ready(case["ready"], name)
    need(len({case["suite"] for case in cases}) >= 2, "Choose two different encoder configurations.")
    need(isinstance(checks, list), "checks must be a list.")
    fm = catalog.get("fm_claims")
    if fm is not None:
        need(isinstance(fm, dict) and fm and len(checks) == len(fm), "Missing executable FM-Agent CK.")
    if any("members" in c for c in checks) or (fm and any("members" in c for c in fm.values())):
        need(fm is not None and len({c["id"] for c in checks}) == len(fm), "Invalid parent CK identities")
        leaves = {}
        for c in checks:
            need(c["id"] in fm, "Unknown FM-Agent parent CK")
            source = fm[c["id"]]
            if "members" in c:
                need(set(c) == {"id","module","statement","cases","mode","members"}, "Invalid all_of fields")
                validate_members(c["members"], c["module"], source["claim"], bool(source.get("correction")))
                need(c["members"] == source["members"], "Changed required members")
            else:
                need("members" not in source, "Lost required members")
            for leaf in expand([c]):
                leaves[leaf["id"]] = {**source, "layer": ("L1" if "oracle" in leaf else "L2")} if "members" in c else source
        fm = leaves
    identifiers, counts = set(), Counter()
    checks = list(expand(checks))
    for ck in checks:
        fields = {"id", "module", "statement", "cases", "mode"}
        l1 = fm is not None and isinstance(ck, dict) and "oracle" in ck
        special = "remaining" in ck or "pending_end" in ck
        extra = ({"remaining","mask"} if "remaining" in ck else {"pending_end"}) if special else (
            {"oracle"} if l1 else {"when","expect","after"})
        need(isinstance(ck, dict) and set(ck) == fields | extra and (not special or fm is not None),
             "Invalid CK fields for the selected verification layer.")
        key, module = ck["id"], ck["module"]
        need(isinstance(key, str) and CK_ID.fullmatch(key) and key not in identifiers, "Invalid or duplicate CK ID.")
        need(isinstance(module, str) and module in catalog["modules"], f"{key}: select a listed module.")
        identifiers.add(key)
        counts[module] += 1
        need(isinstance(ck["statement"], str) and bool(ck["statement"].strip()), f"{key}: write the natural-language CK.")
        need(isinstance(ck["cases"], list) and ck["cases"] and
             all(isinstance(name, str) and name in names for name in ck["cases"]) and
             len(set(ck["cases"])) == len(ck["cases"]), f"{key}: assign one or more distinct test cases.")
        if fm is not None:
            source = fm.get(key)
            need(source and source["module"] == module and source["claim"] == ck["statement"]
                 and source["layer"] == ("L1" if l1 else "L2") and ck["mode"] == "all"
                 and set(ck["cases"]) == names, "FM-Agent identity, scope or layer changed.")
            if special:
                need("members" in source and module == "dsce_frame_output"
                     and set(TAIL_PORTS) <= catalog["modules"][module]["ports"].keys(), "Unbound chunk tail check")
                continue
            if l1:
                parts = ck["oracle"]
                need(isinstance(parts, list) and parts and len(set(parts)) == len(parts)
                     and all(k in ("pps", "payload", "chunks") and f"[L1:{k}]" in source["claim"] for k in parts),
                     f"{key}: invalid project C observation.")
                continue
        need(ck["mode"] in ("all", "some") and type(ck["after"]) is int and ck["after"] in (0, 1),
             f"{key}: mode is all/some and after is 0/1.")
        ports = catalog["modules"][module]["ports"]
        observes_output = False
        for rule in ("when", "expect"):
            need(isinstance(ck[rule], list) and ck[rule], f"{key}: {rule} needs a nonempty predicate list.")
            for expr in ck[rule]:
                need(isinstance(expr, list) and len(expr) == 3 and isinstance(expr[0], str) and
                     isinstance(expr[1], str) and expr[1] in OPS, f"{key}: invalid predicate {expr}.")
                left, op, right = expr
                for operand in (left, right):
                    if type(operand) is int:
                        need(0 <= operand < 2**64, f"{key}: constants are unsigned 64-bit values.")
                    else:
                        need(isinstance(operand, str) and operand.removeprefix("prev.") in ports,
                             f"{key}: unknown port {operand}.")
                        observes_output |= rule == "expect" and ports[operand.removeprefix("prev.")][0] == "out"
                need(left != right, f"{key}: comparison with itself.")
                if rule == "expect" and ck["after"] == 0:
                    need(expr not in ck["when"], f"{key}: expectation repeats its own trigger.")
                if isinstance(right, str):
                    sizes = [ports[arg.removeprefix("prev.")][1] for arg in (left, right)]
                    if max(sizes) > 64:
                        need(op in ("eq", "ne") and sizes[0] == sizes[1], f"{key}: compare equal-width packed ports with eq/ne.")
                else:
                    size = ports[left.removeprefix("prev.")][1]
                    compatible = right < 2**size if size <= 64 else right == 0 and op in ("eq", "ne")
                    need(compatible, f"{key}: wide packed ports may be compared with zero or an equal-width port using eq/ne.")
        need(observes_output, f"{key}: expect must observe an output of {module}.")
    need(fm is not None or (set(counts) == set(catalog["modules"]) and all(n >= 2 for n in counts.values())),
         f"Need at least two distinct CKs for each module; observed {dict(counts)}.")
    need({name for ck in checks for name in ck["cases"]} == names, "Assign at least one CK to every test case.")
    signatures = [json.dumps([c["module"], c["mode"], c["after"], sorted(c["when"], key=str),
                              sorted(c["expect"], key=str)]) for c in checks if "when" in c]
    need(len(signatures) == len(set(signatures)), "Do not duplicate identical checks.")
    return doc


def port_paths(checks, catalog):
    return sorted({catalog["modules"][ck["module"]]["instance"] + "." + port.removeprefix("prev.")
                   for ck in checks for rule in ("when", "expect") for lhs, _, rhs in ck[rule]
                   for port in (lhs, rhs) if isinstance(port, str)})


def operand(field, indexes, path):
    if type(field) is int:
        return lambda row, previous: field
    idx = indexes[path + "." + field.removeprefix("prev.")]
    if field.startswith("prev."):
        return lambda row, previous: previous[idx] if previous is not None else None
    return lambda row, previous: row[idx]


def fingerprint_zero(width):
    digest = 14695981039346656037
    for _ in range((width + 31) // 32):
        digest = (digest * 1099511628211) & ((1 << 64) - 1)
    return digest


def compile_rule(items, indexes, path, ports):
    result = []
    for left, op, right in items:
        width = ports[left.removeprefix("prev.")][1]
        if type(right) is int and width > 64:
            right = fingerprint_zero(width)
        result.append((operand(left, indexes, path), OPS[op], operand(right, indexes, path)))
    return result


def matches(compiled, row, previous):
    for left, op, right in compiled:
        a, b = left(row, previous), right(row, previous)
        if a is None or b is None or not op(a, b):
            return False
    return True


def samples(path, checks, catalog):
    with path.open() as stream:
        indexes = {field: index for index, field in enumerate(stream.readline().split(), start=1)}
        prepared = []
        for ck in checks:
            module = catalog["modules"][ck["module"]]
            instance, ports = module["instance"], module["ports"]
            outcome = {"triggered": 0, "matched": 0, "first_match": None, "first_mismatch": None}
            prepared.append((ck, compile_rule(ck["when"], indexes, instance, ports),
                             compile_rule(ck["expect"], indexes, instance, ports), outcome))
        previous = older = None
        for line in stream:
            row = tuple(map(int, line.split()))
            for ck, when, expect, outcome in prepared:
                trigger_row, trigger_previous = (previous, older) if ck["after"] else (row, previous)
                if trigger_row is None or not matches(when, trigger_row, trigger_previous):
                    continue
                outcome["triggered"] += 1
                if matches(expect, row, previous):
                    outcome["matched"] += 1
                    if outcome["first_match"] is None:
                        outcome["first_match"] = {"trigger_cycle": trigger_row[0], "observed_cycle": row[0]}
                elif outcome["first_mismatch"] is None:
                    outcome["first_mismatch"] = {
                        "trigger_cycle": trigger_row[0], "observed_cycle": row[0],
                        "expected_checks": [
                            {"expression": expr, "values": [left(row, previous), right(row, previous)]}
                            for expr, (left, op, right) in zip(ck["expect"], expect, strict=True)
                            if not matches(((left, op, right),), row, previous)
                        ],
                    }
            older, previous = previous, row
    return {ck["id"]: outcome for ck, _, _, outcome in prepared}


def trigger_term_observations(path, checks, catalog):
    """Measure which terms of an unreached trigger occurred in the RTL trace."""
    with path.open() as stream:
        indexes = {field: index for index, field in enumerate(stream.readline().split(), start=1)}
        prepared = {}
        for ck in checks:
            module = catalog["modules"][ck["module"]]
            rules = compile_rule(ck["when"], indexes, module["instance"], module["ports"])
            terms = [
                (left, op, right, {"expression": term, "true_cycles": 0, "first_true_cycle": None})
                for term, (left, op, right) in zip(ck["when"], rules, strict=True)
            ]
            prepared[ck["id"]] = (ck["after"], terms)
        previous = older = None
        for line in stream:
            row = tuple(map(int, line.split()))
            for after, terms in prepared.values():
                sampled, preceding = (previous, older) if after else (row, previous)
                if sampled is None:
                    continue
                for left, op, right, observation in terms:
                    a, b = left(sampled, preceding), right(sampled, preceding)
                    if a is not None and b is not None and op(a, b):
                        observation["true_cycles"] += 1
                        if observation["first_true_cycle"] is None:
                            observation["first_true_cycle"] = sampled[0]
            older, previous = previous, row
    return {ck_id: [term[3] for term in terms] for ck_id, (_, terms) in prepared.items()}


def checkpoint_failures(plan, report, catalog, simulation):
    """Attach the checked instance, wiring, and simulator evidence to failed CKs."""
    failures = {}
    not_triggered = {}
    for ck in plan["checks"]:
        ck_id = ck["id"]
        result = report["checkpoints"][ck_id]
        if result["passed"]:
            continue
        if "members" in ck:
            failures[ck_id] = {"reason": "Not all members passed", "missing": result["missing"],
                               "mismatches": result["mismatches"], "members": result["members"]}
            continue
        if "oracle" in ck:
            failures[ck_id] = {"reason": "project C comparison failed or absent", "cases": result["cases"]}
            continue
        module = catalog["modules"][ck["module"]]
        referenced = {value.removeprefix("prev.") for term in ck["when"] + ck["expect"]
                      for value in (term[0], term[2]) if isinstance(value, str)}
        controls = {port for port, shape in module["ports"].items() if shape == ["in", 1]}
        cases = {name: dict(case) for name, case in result["cases"].items()}
        failures[ck_id] = {
            "instance": module["instance"], "triggered": result["triggered"], "matched": result["matched"],
            "reason": "unmet expectation" if result["triggered"] else "no witness",
            "rule": {name: ck[name] for name in ("when", "expect", "mode", "after")},
            "ports": {port: {"direction": module["ports"][port][0], "bits": module["ports"][port][1],
                             "sample": "fingerprint" if module["ports"][port][1] > 64 else "value"}
                      for port in sorted(referenced)},
            "input_bindings": {port: evidence for port, evidence in module.get("input_bindings", {}).items()
                               if port in referenced | controls},
            "cases": cases,
        }
        if result["triggered"] == 0:
            for case in cases:
                not_triggered.setdefault(case, []).append(ck)
    for case, checks in not_triggered.items():
        trace = simulation / "verilator" / case / "module-probes-0.tsv"
        for ck_id, terms in trigger_term_observations(trace, checks, catalog).items():
            failures[ck_id]["cases"][case]["trigger_term_observations"] = terms
    return failures


def render_plan(doc, catalog):
    lines = ["# DSC 模块级验证计划", "", doc["strategy"], ""]
    if "fm_claims" in catalog:
        for ck in doc["checks"]:
            src = catalog["fm_claims"][ck["id"]]
            lines.extend([f"## {src['checkpoint_id']} · {src['layer']}", "", ck["statement"],
                          "", f"用例 {'、'.join(ck['cases'])}", ""])
            if src.get("correction"):
                lines.extend(["修订说明：" + src["correction"], ""])
            for i, part in enumerate(ck.get("members", []), 1):
                lines.append(f"- S{i:02d} · " + json.dumps(part, ensure_ascii=False))
        return "\n".join(lines)
    for module, item in catalog["modules"].items():
        lines.extend((f"## {module}", f"<FG-{module.removeprefix('dsce_').upper().replace('_', '-')}>",
                      "", f"**观测实例** `{item['instance']}`", "", "### 模块输出检查", "<FC-BEHAVIOR>", ""))
        for ck in doc["checks"]:
            if ck["module"] == module:
                lines.append(f"- <{ck['id']}> {ck['statement'].strip()} 用例：{', '.join(ck['cases'])}。")
        lines.append("")
    return "\n".join(lines)


def run_case(case, *, model, rtl, yaml, inputs, out, fixtures, checks, catalog):
    name = case["id"]
    cfg, ready = materialize_case(inputs, out, case, fixtures)
    names = [ck for ck in checks if name in ck["cases"]]
    try:
        valid = check_frame(model, out / "inputs", out, cfg, yaml, ready)
        result = {"id": name, "functional": valid, "passed": False, "probes": {}}
        for ck in names:
            if "oracle" in ck:
                selected = {k: valid["comparison"][k] for k in ck["oracle"]}
                observed = all(v["compared"] > 0 for v in selected.values())
                matched = observed and all(v["differences"] == 0 for v in selected.values())
                result["probes"][ck["id"]] = {"triggered": int(observed), "matched": int(matched),
                                             "project_c": selected}
        names = [ck for ck in names if "oracle" not in ck]
        if not valid["passed"]:
            return result
        probes = ready.with_name("probe-ports.txt") if names else None
        if probes:
            ports = set(port_paths([c for c in names if "when" in c], catalog))
            tail = [c for c in names if "remaining" in c or "pending_end" in c]
            if tail:
                instance = catalog["modules"]["dsce_frame_output"]["instance"]
                ports.update(instance + "." + port for port in TAIL_PORTS)
            probes.write_text("\n".join(sorted(ports)) + "\n")
        rtl_row, = check_suite(rtl, out / "inputs", out, name, 1, ready, probes)
        result["rtl"] = rtl_row
        if probes:
            trace = out / "verilator" / name / "module-probes-0.tsv"
            result["probes"].update(samples(trace, [c for c in names if "when" in c], catalog))
            if tail:
                observed = observe_tail(trace, instance, out / "inputs" / name / "frame_0.dsc")
                result["probes"].update({c["id"]: observed[c.get("remaining", 0)] for c in tail})
        result["passed"] = rtl_row["passed"]
        return result
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        logs = [out / "verilator" / name / "stderr.log", out / "chronon" / name / "0/stderr.log"]
        return {"id": name, "passed": False, "error": next(
            (p.read_text()[-1100:].strip() for p in logs if p.is_file() and p.stat().st_size), str(error))}


def evaluate(model, rtl, yaml, inputs, catalog_path, plan_path, out, jobs=2):
    catalog = json.loads(catalog_path.read_text())
    doc = load_plan(plan_path, catalog)
    manifest = json.loads((inputs / "cases.json").read_text())
    fixtures = {(case["suite"], case["frame"]): case for case in manifest["cases"]}
    out.mkdir(parents=True)
    shutil.copyfile(plan_path, out / "module-tests.json")
    shutil.copyfile(catalog_path, out / "catalog.json")
    (out / "plan.md").write_text(render_plan(doc, catalog))
    runner = partial(run_case, model=model, rtl=rtl, yaml=yaml, inputs=inputs, out=out, fixtures=fixtures,
                     checks=list(expand(doc["checks"])), catalog=catalog)
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        rows = list(pool.map(runner, doc["cases"]))
    outcomes = {}
    for ck in expand(doc["checks"]):
        key = ck["id"]
        seen = {row["id"]: row["probes"][key] for row in rows if key in row.get("probes", {})}
        triggered = sum(row["triggered"] for row in seen.values())
        matched = sum(row["matched"] for row in seen.values())
        passed = (triggered > 0 and matched == triggered) if ck["mode"] == "all" else (matched > 0)
        if "fm_claims" in catalog:
            passed = passed and len(seen) == len(doc["cases"])
            if "oracle" in ck:
                passed = passed and triggered == len(doc["cases"])
        outcomes[key] = {"module": ck["module"], "mode": ck["mode"], "triggered": triggered,
                         "matched": matched, "passed": passed, "cases": seen}
    outcomes = aggregate(doc["checks"], outcomes)
    report = {"passed": all(row["passed"] for row in rows) and all(row["passed"] for row in outcomes.values()),
              "sha256": {key: digest(path) for key, path in {
                  "model": model, "rtl": rtl, "chronon_yaml": yaml, "source_cases": inputs / "cases.json",
                  "catalog": catalog_path, "module_tests": plan_path}.items()},
              "project_c_passed": sum(row.get("functional", {}).get("passed", False) for row in rows),
              "rtl_passed": sum(row.get("rtl", {}).get("passed", False) for row in rows),
              "rtl_cycles": sum(row.get("rtl", {}).get("top", {}).get("counts", {}).get("cycle", 0) for row in rows),
              "cases": rows, "checkpoints": outcomes}
    write_report(out / "summary.json", report)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("model", "rtl", "yaml", "inputs", "catalog", "plan", "out"):
        parser.add_argument(f"--{name}", required=True, type=Path)
    parser.add_argument("--jobs", default=2, type=int)
    args = parser.parse_args()
    report = evaluate(args.model, args.rtl, args.yaml, args.inputs, args.catalog, args.plan, args.out, args.jobs)
    print(json.dumps({key: report[key] for key in ("passed", "project_c_passed", "rtl_passed", "rtl_cycles")}))
    return not report["passed"]


if __name__ == "__main__":
    raise SystemExit(main())
