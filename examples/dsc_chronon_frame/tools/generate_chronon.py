"""Bind a DSC Slang elaboration to the Chronon C++ model templates."""
import argparse
import json
import re
from pathlib import Path

import yaml

from extract import abi, extract
from extract_frame import topology

STATEFUL = {
    "dsce_cfg_pps": ("CfgPps", ("MAX_WIDTH", "MAX_HEIGHT", "OUTPUT_CAPACITY")),
    "dsce_band_input": ("BandInput", ("MAX_FRAME_WIDTH", "MAX_BAND_HEIGHT")),
    "dsce_frame_output": ("FrameOutput", ("MAX_BAND_HEIGHT", "MAX_CHUNK_BYTES")),
    "dsce_pixel_buffer": ("PixelBuffer", ("MAX_WIDTH",)),
    "dsce_line_buffer": ("LineBuffer", ("MAX_WIDTH",)),
    "dsce_bp_search": ("BlockPrediction", ("MAX_WIDTH",)),
    "dsce_substream_mux": ("Mux", ()),
    "dsce_output_buffer": ("OutputBuffer", ("CAPACITY", "MAX_HEIGHT")),
}
LOGIC = {
    "dsce_pixel_frontend": "PixelFrontend", "dsce_ich": "Ich",
    "dsce_pred_quant_recon": "Pqr", "dsce_flatness": "Flatness", "dsce_entropy": "Entropy",
    "dsce_mode_select": "ModeSelect", "dsce_rate_control": "RateControl",
}
FRAME_PARAMS = ("MAX_FRAME_WIDTH", "MAX_BAND_HEIGHT", "MAX_CHUNK_BYTES")

CORE_PARAMS = (
    ("u_cfg", "dsce_cfg_pps"), ("u_pixels", "dsce_pixel_buffer"),
    ("u_lines", "dsce_line_buffer"), ("u_bp", "dsce_bp_search"),
    ("u_mux", "dsce_substream_mux"), ("u_output", "dsce_output_buffer"),
)
CORE_FUNCTIONS = (
    ("u_frontend", "dsce_pixel_frontend"), ("u_history", "dsce_ich"),
    ("u_pqr", "dsce_pred_quant_recon"), ("u_flat", "dsce_flatness"),
    ("u_ich", "dsce_ich"), ("u_entropy_init", "dsce_entropy"),
    ("u_decision", "dsce_mode_select"), ("u_entropy_zero", "dsce_entropy"),
    ("u_mode", "dsce_mode_select"), ("u_offset", "dsce_rate_control"),
    ("u_rate", "dsce_rate_control"),
)
LANE_PORTS = {
    "cfg_ready": "core_cfg_ready", "cfg_payload": "core_cfg",
    "start_ready": "core_start_ready", "pixel_valid": "read_valid",
    "pixel_data": "read_data", "pixel_ready": "core_pixel_ready",
    "out_ready": "core_out_ready", "out_valid": "core_out_valid", "out_data": "core_out_data",
    "chunk_valid": "core_chunk_valid", "chunk_bytes": "core_chunk_data", "slice_done": "core_done",
    "error_valid": "core_error", "error_code": "core_error_code",
    "recon_valid": "recon_valid", "recon_x": "core_recon_x", "recon_y": "core_recon_y",
    "peak_output_bytes": "core_peak",
}


def unwrap(expr):
    while expr and expr["kind"] in {"Assignment", "Conversion"}:
        expr = expr["left"] if expr["kind"] == "Assignment" else expr["operand"]
    return expr


def constant(expr, enum):
    while expr.get("op") == "Conversion":
        expr = expr["arg"]
    return expr["constant"] if "constant" in expr else enum[expr["signal"]]


def controller_parameters(ctrl):
    if ctrl["clock"]["edge"] != "rising" or not ctrl["reset"]["synchronous"]:
        raise ValueError("The DSC controller model requires a rising clock and synchronous reset")
    params = {"reset_active": int(ctrl["reset"]["active"])}
    for name, expr in ctrl["reset"]["values"].items():
        params[f"{name}_bits"] = ctrl["ports"][name]["bits"]
        params[f"reset_{name}"] = constant(expr, ctrl["enum"])
    return params


def generate(frame, ctrl, policy, workers):
    top = frame["top"]
    instances = frame["instances"]
    if instances[top]["module"] != "dsce_frame_top":
        raise ValueError("Expected the DSC frame top")
    names = {path: re.sub(r"[^a-zA-Z0-9]+", "_", path).rstrip("_") for path in instances}
    if len(names) != len(set(names.values())):
        raise ValueError("Instance names collided during Chronon conversion")
    bound = set()
    links = []

    def binding(path, port):
        return unwrap(instances[path]["ports"][port]["binding"])

    def child(parent, rel, kind):
        path = f"{parent}.{rel}"
        node = instances[path]
        if (node["parent"], node["module"]) != (parent, kind):
            raise ValueError(f"Unexpected hierarchy for {path}")
        bound.add(path)
        return path

    def shared_net(a, out, b, inp):
        left, right = binding(a, out), binding(b, inp)
        if not left or left != right:
            raise ValueError(f"AST net mismatch between {a}.{out} and {b}.{inp}")
        return [f"{a}.{out}", f"{b}.{inp}", left]

    def lane(path):
        indexes = set()
        for port, signal in LANE_PORTS.items():
            expr = binding(path, port)
            if expr["kind"] != "ElementSelect" or expr["value"].get("symbol") != signal:
                raise ValueError(f"Unexpected lane binding for {path}.{port}")
            indexes.add(int(expr["selector"]["constant"]))
        index, = indexes
        return index

    units = {}
    for path, node in instances.items():
        kind = node["module"]
        processes = node["clocked_processes"]
        if kind in LOGIC:
            if processes:
                raise ValueError(f"Unexpected clocked process in combinational module {path}")
        elif len(processes) != 1 or any(
            (p["event"], p["edge"], p["clock"], p["synchronous_active_low_reset"])
            != ("SignalEvent", "PosEdge", "clk", True) for p in processes
        ):
            raise ValueError(f"Unsupported clock or reset for {path}")
        if processes and path != top:
            for pin in ("clk", "rst_n"):
                if binding(path, pin).get("symbol") != pin:
                    raise ValueError(f"{path}.{pin} must connect to the shared clock/reset")
        params = {}
        if kind in STATEFUL or kind == "dsce_frame_top":
            keys = STATEFUL[kind][1] if kind in STATEFUL else FRAME_PARAMS
            params = {k.lower(): node["parameters"][k] for k in keys}
        elif kind == "dsce_slice_ctrl":
            params = controller_parameters(ctrl)
        elif kind not in LOGIC and kind != "dsce_top":
            raise ValueError(f"Unsupported DSC module {kind}")
        units[names[path]] = {"type": kind}
        if params:
            units[names[path]]["params"] = params

    def channel(a, out, b, inp, delay, evidence):
        units[names[a]].setdefault("port", {})[out] = {"to": f"{names[b]}.{inp}", "delay": delay}
        links.append({"from": f"{names[a]}.{out}", "to": f"{names[b]}.{inp}",
                      "chronon_phase_delay": delay, "ast_ports": evidence})

    slice_paths = sorted((lane(path), path) for path, n in instances.items()
                         if n["parent"] == top and n["module"] == "dsce_top")
    if [i for i, _ in slice_paths] != [0, 1]:
        raise ValueError("Expected two slice lanes in the frame AST")
    bound.update([top, *(path for _, path in slice_paths)])

    def stateful(path, kind):
        return f'stateful<dsc::{STATEFUL[kind][0]}>(units, "{names[path]}")'

    def logic(path):
        kind = LOGIC[instances[path]["module"]]
        return f'logic<LogicKind::{kind}>(units, "{names[path]}")'

    def activity_list(items):
        return ",\n".join(f"        {item}" for item in items)

    frame_children = [(child(top, rel, kind), kind) for rel, kind in (
        ("u_frame_cfg", "dsce_cfg_pps"), ("u_input", "dsce_band_input"),
        ("u_output", "dsce_frame_output"))]
    frame_bindings = activity_list([stateful(path, kind) for path, kind in frame_children])
    root_input, root_output = frame_children[1][0], frame_children[2][0]
    for port, signal in {"read_data": "read_data", "read_valid": "read_valid"}.items():
        if binding(root_input, port).get("symbol") != signal:
            raise ValueError(f"Unexpected frame input bank binding for {port}")
    for port, signal in {"write_data": "core_out_data", "write_valid": "core_out_valid",
                         "write_ready": "core_out_ready", "chunk_size": "core_chunk_data"}.items():
        if binding(root_output, port).get("symbol") != signal:
            raise ValueError(f"Unexpected frame output bank binding for {port}")

    connections = []
    lines = []
    for index, path in slice_paths:
        controller = child(path, "u_control", "dsce_slice_ctrl")
        host_to_core = {"cfg_payload", "pixel_valid", "pixel_data", "out_ready"}
        channel(top, f"request{index}", path, "request", 1,
                {p: binding(path, p) for p in LANE_PORTS if p in host_to_core})
        channel(path, "response", top, f"response{index}", 0,
                {p: binding(path, p) for p in LANE_PORTS if p not in host_to_core})
        state_ports = {"phase", "group_base", "row", "sample_index"}
        control_in = {p: binding(controller, p) for p in instances[controller]["ports"] if p not in state_ports}
        control_out = {p: binding(controller, p) for p in state_ports}
        if any(control_out[p].get("symbol") != p for p in state_ports):
            raise ValueError(f"Unexpected registered state binding for {controller}")
        channel(path, "ctrl_request", controller, "request", 0, control_in)
        channel(controller, "state", path, "ctrl_state", 1, control_out)

        storage = {rel: (child(path, rel, kind), kind) for rel, kind in CORE_PARAMS}
        kernels = {rel: child(path, rel, kind) for rel, kind in CORE_FUNCTIONS}
        remaining = [child(path, f"parallel_entropy[{i}].u_entropy", "dsce_entropy") for i in (1, 2, 3)]
        connections.extend([
            shared_net(kernels["u_frontend"], "samples", storage["u_pixels"][0], "in_samples"),
            shared_net(storage["u_pixels"][0], "line_full", controller, "line_full"),
            shared_net(storage["u_bp"][0], "prediction_valid", controller, "prediction_valid"),
            shared_net(kernels["u_pqr"], "result", kernels["u_flat"], "request"),
            shared_net(kernels["u_flat"], "result", kernels["u_ich"], "request"),
            shared_net(storage["u_mux"][0], "out_data", storage["u_output"][0], "in_data"),
            shared_net(storage["u_mux"][0], "out_valid", storage["u_output"][0], "in_valid"),
            shared_net(storage["u_output"][0], "in_ready", storage["u_mux"][0], "out_ready"),
            shared_net(storage["u_mux"][0], "push_ready", controller, "mux_push_ready"),
        ])
        flags = [logic(kernels[rel]) for rel, _ in CORE_FUNCTIONS]
        flags.insert(8, "{" + ", ".join("&" + logic(name) for name in remaining) + "}")
        lines.append(f'''    unit<SliceUnit>(units, "{names[path]}").model = std::make_unique<dsc::Slice>(
{activity_list([stateful(p, kind) for p, kind in storage.values()])},
        dsc::SliceKernels{{
{activity_list(flags)}
        }});''')
    if bound != instances.keys():
        raise ValueError(f"Unbound DSC hierarchy entries: {instances.keys() - bound}")

    registrations = []
    for kind in sorted(frame["module_definitions"]):
        if kind in STATEFUL:
            cls = f"StatefulUnit<dsc::{STATEFUL[kind][0]}>"
        elif kind in LOGIC:
            cls = f"CombinationalUnit<LogicKind::{LOGIC[kind]}>"
        else:
            cls = {"dsce_top": "SliceUnit", "dsce_frame_top": "FrameUnit",
                   "dsce_slice_ctrl": "ControllerUnit"}[kind]
        registrations.append(f'    registry.registerFactory<{cls}>("{kind}", {cls}::unit_description);')

    def joined(seq):
        return "\n".join(seq)

    count_entries = [f'    {{"{path}", "{names[path]}"}}' for path in instances]
    ctrl_entries = ", ".join('"' + names[p + ".u_control"] + '"' for _, p in slice_paths)
    core_entries = ", ".join('"' + names[p] + '"' for _, p in slice_paths)
    selected_units = ",\n".join(count_entries)
    header = f'''// Generated from Slang frame AST. SHA-256: {frame["source_ast_sha256"]}
#pragma once
#include "chronon_units.hpp"

namespace dsc_chronon {{
inline constexpr char frame_name[] = "{names[top]}";
inline constexpr std::array<const char*, 2> slice_names{{{core_entries}}};
inline constexpr std::array<const char*, 2> controller_names{{{ctrl_entries}}};
inline constexpr unsigned module_definitions = {len(frame["module_definitions"])};
struct Instance {{ const char* rtl_path; const char* runtime_name; }};
inline constexpr std::array<Instance, {len(instances)}> instances{{{{
{selected_units}
}}}};

inline void register_units() {{
    auto& registry = chronon::FactoryRegistry::instance();
{joined(registrations)}
}}

inline void bind_models(const UnitMap& units) {{
    auto& top = unit<FrameUnit>(units, frame_name);
    const auto& geometry = top.geometry;
    top.model = std::make_unique<dsc::FramePeripherals>(
        geometry.max_frame_width, geometry.max_band_height, geometry.max_chunk_bytes,
{frame_bindings});
{joined(lines)}
}}
}}
'''
    config = {"simulation": {"name": "dsc", "num_workers": workers,
                             "execution_policy": policy, "unit": units}}
    audit = {"ast_sha256": frame["source_ast_sha256"], "module_definitions": len(frame["module_definitions"]),
             "instances": {path: {"runtime_name": names[path], **node} for path, node in instances.items()},
             "native_channels": links, "shared_ast_nets_in_cpp": connections}
    return config, header, audit


def write_outputs(frame_ast, controller_ast, output, policy="sequential", workers=1):
    frame = topology(frame_ast)
    ctrl = extract(controller_ast)
    config, header, audit = generate(frame, ctrl, policy, workers)
    output.mkdir(parents=True, exist_ok=True)
    (output / "frame.chronon.yaml").write_text(yaml.safe_dump(config, sort_keys=False))
    (output / "bindings.hpp").write_text(header)
    (output / "dsce_ctrl_abi.h").write_text(abi(ctrl))
    (output / "ast-bindings.json").write_text(json.dumps(audit, indent=2) + "\n")
    return audit


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("frame_ast", type=Path)
    parser.add_argument("controller_ast", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--policy", choices=("sequential", "auto"), default="sequential")
    parser.add_argument("--workers", type=int, default=1)
    args = parser.parse_args()
    if args.workers < 1:
        parser.error("workers must be positive")
    audit = write_outputs(args.frame_ast, args.controller_ast, args.output, args.policy, args.workers)
    print(f"{audit['module_definitions']} definitions, {len(audit['instances'])} instances, "
          f"{len(audit['native_channels'])} native channels")


if __name__ == "__main__":
    main()
