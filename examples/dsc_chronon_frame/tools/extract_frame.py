"""Export the elaborated frame topology and resolved parameters as YAML."""
import argparse
from hashlib import file_digest
import json
from pathlib import Path

import yaml

from extract import loc, symbol, walk


def parameters(body):
    return {p["name"]: int(p["value"]) for p in body["members"]
            if p.get("kind") == "Parameter" and p["value"].lstrip("-").isdigit()}


def connection_tree(value):
    if isinstance(value, list):
        return [connection_tree(v) for v in value]
    if not isinstance(value, dict):
        return value
    keys = {"kind", "op", "left", "right", "value", "constant", "selector", "operand", "operands",
            "conditions", "expr", "symbol", "member", "range", "args", "name", "selectionKind"}
    result = {}
    for key, item in value.items():
        if key in keys:
            result[key] = symbol(item) if key in {"symbol", "member"} else connection_tree(item)
    return result


def clocked_processes(members):
    def has_low_reset(condition):
        kind = condition["kind"]
        if kind == "Conversion":
            return has_low_reset(condition["operand"])
        if kind == "UnaryOp" and condition.get("op") == "LogicalNot":
            operand = condition["operand"]
            return operand["kind"] == "NamedValue" and symbol(operand["symbol"]) == "rst_n"
        if kind == "BinaryOp" and condition.get("op") == "LogicalOr":
            return has_low_reset(condition["left"]) or has_low_reset(condition["right"])
        return False

    result = []
    for node in members:
        if node.get("procedureKind") != "AlwaysFF":
            continue
        body = node["body"]
        timing = body.get("timing", {})
        event = timing.get("expr", {})
        guard = body.get("stmt", {})
        while guard["kind"] in {"List", "Block"}:
            guard = guard["list"][0] if guard["kind"] == "List" else guard["body"]
        result.append({"event": timing.get("kind"), "edge": timing.get("edge"),
                       "clock": symbol(event.get("symbol", "")),
                       "synchronous_active_low_reset": guard["kind"] == "Conditional"
                           and any(has_low_reset(c["expr"]) for c in guard["conditions"]),
                       "at": loc(timing), "reset_at": loc(guard)})
    return result


def topology(path):
    design = json.loads(path.read_text())["design"]
    bodies = {node["addr"]: node for node in walk(design) if node.get("kind") == "InstanceBody"}
    nodes = {}
    types = {}

    def instance(item, name, parent):
        body = item["body"]
        if isinstance(body, str):
            address, _, _ = body.partition(" ")
            body = bodies[int(address)]
        module = body["name"]
        ports = [p for p in body["members"] if p["kind"] == "Port"]
        types.setdefault(module, {"source": loc(body), "ports": {
            p["name"]: {"direction": p["direction"], "at": loc(p)} for p in ports}})
        nodes[name] = {"module": module, "parent": parent, "parameters": parameters(body),
                       "source": loc(item), "ports": {},
                       "clocked_processes": clocked_processes(body["members"])}
        for c in item["connections"]:
            cport = c["port"]
            expression = c.get("expr")
            nodes[name]["ports"][cport["name"]] = {
                "direction": cport["direction"], "at": loc(expression or cport),
                "binding": connection_tree(expression)}
        members(body["members"], name, name)

    def members(items, scope, parent):
        for node in items:
            kind = node["kind"]
            if kind == "Instance":
                instance(node, f"{scope}.{node['name']}", parent)
            elif kind == "GenerateBlockArray":
                for block in node["members"]:
                    if block["kind"] == "GenerateBlock" and not block["isUninstantiated"]:
                        index = parameters(block)[symbol(node["loopVariable"])]
                        members(block["members"], f"{scope}.{node['name']}[{index}]", parent)
            elif kind == "GenerateBlock" and not node["isUninstantiated"]:
                members(node["members"], f"{scope}.{node['name'] or 'genblk' + str(node['constructIndex'])}",
                        parent)

    root, = [item for item in design["members"] if item["kind"] == "Instance"]
    instance(root, root["name"], None)
    with path.open("rb") as source:
        digest = file_digest(source, "sha256").hexdigest()
    return {"schema": 1, "top": root["name"], "source_ast_sha256": digest,
            "module_definitions": types, "instances": nodes}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("ast", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    model = topology(args.ast)
    args.output.write_text(yaml.safe_dump(model, sort_keys=False, allow_unicode=True))
    print(f"{len(model['module_definitions'])} module definitions, {len(model['instances'])} instances")
