"""Extract behavior and binding evidence from Slang JSON without rereading RTL."""
import json
from pathlib import Path
import re

from extract import loc, walk


METADATA = {
    "addr", "source_column", "source_column_start", "source_column_end", "source_file",
    "source_file_start", "source_file_end", "source_line", "source_line_start", "source_line_end",
}
STATE_KINDS = {"ProceduralBlock", "ContinuousAssign", "GenerateBlock", "GenerateBlockArray", "Instance",
               "Subroutine", "Net", "Variable", "Port", "Parameter"}


def ref_name(value):
    return re.sub(r"^\d+ ", "", value) if isinstance(value, str) else value


def simplify_type(ty):
    if isinstance(ty, str):
        return ref_name(ty)
    if ty.get("name"):
        return ty["name"]
    if "range" in ty:
        return [ty["kind"], ty["range"], simplify_type(ty["elementType"])]
    return ty.get("kind")


def project(value):
    if isinstance(value, list):
        return [project(item) for item in value]
    if not isinstance(value, dict):
        return value
    kind = value.get("kind")
    typ = simplify_type(value["type"]) if value.get("type") else None
    if kind == "NamedValue":
        return ["ref", ref_name(value["symbol"]), value.get("constant")] if "constant" in value else ref_name(value["symbol"])
    if kind == "IntegerLiteral":
        return ["literal", value.get("constant", value.get("value")), typ]
    if kind == "MemberAccess":
        return ["member", project(value["value"]), ref_name(value["member"])]
    if kind == "BinaryOp":
        return [value["op"], project(value["left"]), project(value["right"])]
    if kind in {"Conversion", "UnaryOp"}:
        return [value.get("op", kind), typ, project(value["operand"])]
    if kind == "Instance":
        body = value["body"]
        identity = body["name"] if isinstance(body, dict) else ref_name(body)
        return {"instance": value["name"], "definition": identity, "at": loc(value),
                "ports": [[c["port"]["name"], project(c.get("expr"))] for c in value["connections"]]}
    if kind in {"GenerateBlockArray", "GenerateBlock"}:
        compact = {k: project(v) for k, v in value.items() if k not in METADATA and k != "members"}
        compact["members"] = [project(n) for n in value["members"] if n.get("kind") in STATE_KINDS]
        return compact
    result = {}
    for k, v in value.items():
        if k in METADATA:
            continue
        if k == "type":
            result[k] = typ
        elif k in {"symbol", "member", "internalSymbol", "subroutine", "loopVariable", "definition"}:
            result[k] = ref_name(v)
        else:
            result[k] = project(v)
    if kind in STATE_KINDS:
        result["at"] = loc(value)
    return result


def extract_all(path, output):
    tree = json.loads(path.read_text())
    inventory = {}
    seen = set()
    all_calls = {}
    for node in walk(tree["design"]):
        if node.get("kind") != "Subroutine":
            continue
        source = Path(node.get("source_file", "")).name
        if source == "dsce_math_pkg.sv":
            all_calls[node["name"]] = node
    for body in walk(tree["design"]):
        if body.get("kind") != "InstanceBody" or body["name"] in seen:
            continue
        seen.add(body["name"])
        members = [n for n in body["members"] if n["kind"] in STATE_KINDS]
        member_tree = [project(n) for n in members]
        used = {ref_name(n.get("subroutine", "")) for n in walk(members) if n.get("kind") == "Call"}
        package = {}
        pending = list(used)
        while pending:
            name = pending.pop().rsplit("::", 1)[-1]
            if name not in all_calls or name in package:
                continue
            package[name] = project(all_calls[name])
            pending.extend(ref_name(n.get("subroutine", "")) for n in walk(all_calls[name]) if n.get("kind") == "Call")
        bundle = {"definition": body["name"], "at": loc(body), "members": member_tree,
                  "referenced_package_functions": package}
        dest = output / f"{body['name']}.json"
        dest.write_text(json.dumps(bundle, separators=(",", ":")) + "\n")
        inventory[body["name"]] = dest.stat().st_size
    return inventory
