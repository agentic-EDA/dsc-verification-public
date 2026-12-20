"""Extract the synchronous controller's ports, edge, and behavior from elaborated Slang JSON."""
import argparse
from hashlib import file_digest
import json
from pathlib import Path
import re

import yaml


def walk(value):
    if isinstance(value, dict):
        yield value
        for child in value.values():
            yield from walk(child)
    elif isinstance(value, list):
        for child in value:
            yield from walk(child)


def symbol(reference):
    return reference.partition(" ")[2]


def loc(node):
    return {"file": str(Path(node.get("source_file_start", node.get("source_file", ""))).name),
            "line": node.get("source_line_start", node.get("source_line"))}


def integer(text):
    match = re.fullmatch(r"(\d+)'([bBoOdDhH])([0-9a-fA-F]+)", text)
    return int(match[3], {"b": 2, "o": 8, "d": 10, "h": 16}[match[2].lower()]) if match else int(text)


def expr(e):
    kind = e["kind"]
    if kind == "NamedValue":
        return {"signal": symbol(e["symbol"])}
    if kind == "MemberAccess":
        return {"member": symbol(e["member"]), "value": expr(e["value"])}
    if kind == "IntegerLiteral":
        return {"constant": integer(e.get("constant", e["value"]))}
    if kind in {"Conversion", "UnaryOp"}:
        info = e["type"]
        type_name = (info.get("name") or info.get("range")) if isinstance(info, dict) else symbol(info)
        return {"op": e.get("op", kind), "arg": expr(e["operand"]), "type": type_name}
    if kind in {"BinaryOp", "ConditionalOp"}:
        result = {"op": e.get("op", kind), "left": expr(e["left"]), "right": expr(e["right"])}
        if "conditions" in e:
            result["when"] = guards(e)
        return result
    raise ValueError(f"Unsupported AST expression {kind} at {loc(e)}")


def guards(node):
    if any(set(c) != {"expr"} for c in node["conditions"]):
        raise ValueError("Pattern matching in condition is unsupported")
    return [expr(c["expr"]) for c in node["conditions"]]


def statements(node):
    kind = node["kind"]
    if kind == "Block":
        if node["blockKind"] != "Sequential":
            raise ValueError("Only sequential blocks are supported")
        return statements(node["body"])
    if kind == "List":
        return [stmt for child in node["list"] for stmt in statements(child)]
    if kind == "ExpressionStatement" and node["expr"]["kind"] == "Assignment":
        a = node["expr"]
        if not a["isNonBlocking"]:
            raise ValueError(f"Unexpected blocking update at {loc(a)}")
        return [{"target": expr(a["left"]), "value": expr(a["right"]), "at": loc(a)}]
    if kind == "Conditional":
        return [{"if": guards(node), "then": statements(node["ifTrue"]),
                 "else": statements(node["ifFalse"]) if node.get("ifFalse") else [], "at": loc(node)}]
    if kind == "Case" and node["condition"] == "Normal":
        return [{"case": expr(node["expr"]),
                 "arms": [{"labels": [expr(e) for e in i["expressions"]], "then": statements(i["stmt"])}
                          for i in node["items"]],
                 "default": statements(node["defaultCase"]), "at": loc(node)}]
    raise ValueError(f"Unsupported statement {kind} at {loc(node)}")


def width(info):
    if info["kind"] == "ScalarType":
        return 1
    if info["kind"] == "PackedArrayType":
        hi, lo = map(int, re.fullmatch(r"\[(-?\d+):(-?\d+)\]", info["range"]).groups())
        return (abs(hi - lo) + 1) * width(info["elementType"])
    raise ValueError(f"width: unsupported type {info['kind']}")


def extract(path):
    tree = json.loads(path.read_text())
    body, = [node["body"] for node in walk(tree["design"])
             if node.get("kind") == "Instance" and node.get("name") == "dsce_slice_ctrl"]
    members = body["members"]
    sequence, = [p["body"] for p in members if p.get("procedureKind") == "AlwaysFF"]
    edge = sequence["timing"]
    if edge["kind"] != "SignalEvent" or edge["edge"] != "PosEdge":
        raise ValueError("Expected a single rising edge")
    main, = statements(sequence["stmt"])
    condition, = main["if"]
    if condition["op"] != "LogicalNot":
        raise ValueError("Expected an active-low synchronous reset")
    reset = condition["arg"]["signal"]
    phase, = [p for p in walk(tree["design"]) if p.get("kind") == "EnumType" and p["name"] == "phase_t"]
    phase_values = {p["name"]: integer(p["value"]) for p in phase["members"] if p["kind"] == "EnumValue"}
    cfg_fields = {}
    for a in walk(members):
        if a.get("kind") == "MemberAccess" and a["value"].get("kind") == "NamedValue":
            if symbol(a["value"]["symbol"]) == "cfg":
                if a["type"]["name"] != "int":
                    raise ValueError("Unexpected controller configuration field type")
                cfg_fields[symbol(a["member"])] = {"bits": 32, "signed": True}
    ports = {}
    for p in members:
        if p["kind"] != "Port":
            continue
        t = p["type"]
        name = p["name"]
        type_info = ({"members": cfg_fields, "type": symbol(t)} if name == "cfg" else
                     {"bits": width(t) if isinstance(t, dict) else width(phase["baseType"])})
        ports[name] = {"direction": p["direction"], **type_info, "at": loc(p)}
    resets = {p["target"]["signal"]: p["value"] for p in main["then"]}
    code_assignments = [p["assignment"] for p in members if p["kind"] == "ContinuousAssign"]
    with path.open("rb") as file:
        fingerprint = file_digest(file, "sha256").hexdigest()
    return {"schema": 1, "name": body["name"], "slang_ast_sha256": fingerprint,
            "clock": {"port": expr(edge["expr"])["signal"], "edge": "rising", "at": loc(edge)},
            "reset": {"port": reset, "active": 0, "synchronous": True, "values": resets},
            "ports": ports, "enum": phase_values,
            "continuous": [{"target": expr(a["left"]), "value": expr(a["right"]), "at": loc(a)}
                           for a in code_assignments],
            "update": main["else"]}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("ast", type=Path)
    parser.add_argument("yaml", type=Path)
    parser.add_argument("abi", type=Path)
    args = parser.parse_args()
    model = extract(args.ast)
    args.yaml.write_text(yaml.safe_dump(model, sort_keys=False, allow_unicode=True))
    args.abi.write_text(abi(model))


def c_type(bits, signed=False):
    return f"{'int' if signed else 'uint'}{next(n for n in (8, 16, 32, 64) if bits <= n)}_t"


def abi(model):
    lines = ["#pragma once", "#include <stdint.h>", "#ifdef __cplusplus",
             'extern "C" {', "#endif", "enum DscCtrlPhase {"]
    lines += [f"    DSC_PHASE_{name} = {value}," for name,value in model["enum"].items()]
    lines.extend(("};", "typedef struct {"))
    for name, port in model["ports"].items():
        if name in {model["clock"]["port"], model["reset"]["port"]} or port["direction"] != "In":
            continue
        if "members" in port:
            lines.extend(f"    {c_type(d['bits'],d['signed'])} {name}_{field};"
                         for field, d in port["members"].items())
        else:
            lines.append(f"    {c_type(port['bits'])} {name};")
    lines.extend(("} DscCtrlInputs;", "typedef struct {"))
    lines.extend(f"    {c_type(p['bits'])} {name};" for name,p in model["ports"].items()
                 if p["direction"] == "Out")
    lines.extend(("} DscCtrlState;", "void dsce_ctrl_next(const DscCtrlInputs*, const DscCtrlState*, DscCtrlState*);",
                  "#ifdef __cplusplus", "}", "#endif", ""))
    return "\n".join(lines)


if __name__ == "__main__":
    main()
