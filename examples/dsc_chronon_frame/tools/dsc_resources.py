"""DSC storage preflight from elaborated RTL and post-synthesis memory accounting.

The large-array cutoff matches ppa/split_ram.py. Logical capacity is a lower
bound for the storage budget of this architecture, not a mapped macro area.
"""

import json
import tempfile
from collections import Counter
from hashlib import sha256
from pathlib import Path

from source_tree import DSC_REVISION, MANIFEST
from verify_frames import digest

TOP = "dsce_frame_top"
CUTOFF_BITS = 1024
REFERENCE_BYTES = 64 * 1024  # November window-r2 total storage target only.


def budget(config):
    if "storage_budget_bytes" not in config:
        return None
    limit = config["storage_budget_bytes"]
    if type(limit) is not int or limit <= 0:
        raise ValueError("storage_budget_bytes must be a positive integer")
    return limit


def assess(arrays, limit):
    """arrays maps elaborated instance paths to (word width, depth)."""
    if not arrays:
        raise ValueError("Empty large-array inventory for the pinned DSC frame")
    groups = Counter()
    for name, (width, depth) in arrays.items():
        if (
            not isinstance(name, str)
            or not name
            or type(width) is not int
            or type(depth) is not int
            or min(width, depth) <= 0
            or width * depth <= CUTOFF_BITS
        ):
            raise ValueError(f"Invalid large array: {name}")
        groups[name.split(".", 1)[0]] += width * depth
    bits = groups.total()
    threshold = limit if limit is not None else REFERENCE_BYTES
    above = bits > threshold * 8
    status = "not_configured" if limit is None else ("exceeded" if above else "undetermined")
    comparison = "已配置的总存储预算" if limit is not None else "11 月版的总存储参考目标"
    ratio = bits / (8 * threshold)
    messages = []
    if above:
        messages.append(
            f"SRAM 容量风险。{len(arrays)} 个大数组共 {bits / 8192:,.2f} KiB，"
            f"{comparison}为 {threshold / 1024:g} KiB，当前需求是其 {ratio:.2f} 倍。"
        )
        buffers = groups["u_input"] + groups["u_output"]
        if buffers:
            messages.append(
                f"帧输入缓冲占 {groups['u_input'] / 8192:g} KiB，输出缓冲占 {groups['u_output'] / 8192:g} KiB，"
                f"合计占大数组容量的 {buffers / bits:.1%}。"
            )
    if limit is None:
        messages.append("未配置正式预算。64 KiB 仅供跨版本比较。")
    elif not above:
        messages.append("大数组未超过预算，还需核算小数组、寄存器和实际分配的存储宏。")
    messages.append("尚未核验 SRAM 宏映射。标准单元面积不含这些大数组的存储面积。")
    return {
        "revision": DSC_REVISION,
        "top": TOP,
        "large_arrays": len(arrays),
        "large_array_bits": bits,
        "large_array_bytes": (bits + 7) // 8,
        "large_array_kib": round(bits / 8192, 3),
        "bits_by_instance": dict(groups.most_common()),
        "shape_sha256": sha256(json.dumps(arrays, sort_keys=True).encode()).hexdigest(),
        "budget_status": status,
        "storage_budget_bytes": limit,
        "budget_met": False if status == "exceeded" else None,
        "comparison_bytes": threshold,
        "comparison_basis": "configured_budget" if limit is not None else "november_reference_only",
        "ratio": round(ratio, 5),
        "capacity_warning": above,
        "macro_mapping": "not_evaluated",
        "messages": messages,
    }


def inventory_from_yosys(path, limit, top_metrics=None):
    data = json.loads(path.read_text())
    entries = data["entries"]
    arrays = {}
    ports = Counter()
    if (
        data["top"] != TOP
        or len(entries) != data["memory_count"]
        or len({e["MEMID"] for e in entries}) != len(entries)
        or sum(e["bits"] for e in entries) != data["memory_bits"]
    ):
        raise ValueError("Inconsistent frame memory inventory")
    for e in entries:
        w, n, rd, wr = (e[k] for k in ("WIDTH", "SIZE", "RD_PORTS", "WR_PORTS"))
        if (
            any(type(x) is not int for x in (w, n, rd, wr))
            or min(w, n) < 1
            or min(rd, wr) < 0
            or w * n != e["bits"]
        ):
            raise ValueError(f"Invalid Yosys memory shape or port count: {e['MEMID']}")
        if e["bits"] > CUTOFF_BITS:
            arrays[e["MEMID"]] = (w, n)
            ports[rd, wr] += 1
    result = assess(arrays, limit)
    if top_metrics is not None and (
        top_metrics["target"] != TOP
        or top_metrics["raw_memory_bits"] != data["memory_bits"]
        or top_metrics["memory_instances"] != len(entries)
        or top_metrics["excluded_arrays"] != len(arrays)
        or top_metrics["excluded_bits"] != result["large_array_bits"]
    ):
        raise ValueError("Yosys inventory differs from the arrays excluded from PPA")
    rd, wr = max(ports)
    result.update(
        source="yosys_memory_collect",
        status="completed",
        inventory_sha256=digest(path),
        logical_ports=[{"read": r, "write": w, "count": count} for (r, w), count in sorted(ports.items())],
    )
    if rd > 1 or max(w for _, w in ports) > 1:
        result["messages"].append(
            f"需核对并发访问需求。其中 {ports[rd, wr]} 个数组各有 {rd} 个逻辑读口、{wr} 个逻辑写口。"
            "逻辑端口数不能直接当作物理端口数。"
        )
    return result


def rtl_hashes(source):
    manifest = json.loads(MANIFEST.read_text())
    expected = {k: v for k, v in manifest["files_sha256"].items() if k.startswith("rtl/")}
    if (
        manifest["dsce_rtl_cmodel_revision"] != DSC_REVISION
        or len(expected) != 22
        or any(digest(source / k) != v for k, v in expected.items())
    ):
        raise ValueError("Storage check requires the same 22 pinned DSC RTL files as verification")
    return expected


def scan(source):
    """Count static unpacked arrays written with nonblocking assignments in this DSC design."""
    try:
        import pyslang as sl
    except ImportError as exc:
        raise ValueError("Install pyslang==11.0.0 for the RTL storage preflight") from exc
    rtl = source / "rtl"
    comp = sl.ast.Compilation()
    comp.addSyntaxTree(
        sl.syntax.SyntaxTree.fromFiles([str(rtl / f) for f in (rtl / "files.f").read_text().split()])
    )
    roots = [node for node in comp.getRoot().topInstances if node.name == TOP]
    if len(roots) != 1 or any(d.isError() for d in comp.getAllDiagnostics()):
        raise ValueError("Slang failed to elaborate dsce_frame_top")
    declarations, written = {}, set()
    ast = sl.ast

    def visit(node):
        if (
            isinstance(node, ast.VariableSymbol)
            and node.lifetime == ast.VariableLifetime.Static
            and node.type.isUnpackedArray
            and node.type.bitstreamWidth > CUTOFF_BITS
        ):
            declarations[node.hierarchicalPath] = (
                node.type.arrayElementType.bitWidth,
                node.type.fixedRange.width,
            )
        if isinstance(node, ast.AssignmentExpression) and node.isNonBlocking:
            lhs = node.left
            while isinstance(
                lhs, (ast.ElementSelectExpression, ast.RangeSelectExpression, ast.MemberAccessExpression)
            ):
                lhs = lhs.value
            if isinstance(lhs, ast.NamedValueExpression):
                written.add(lhs.symbol.hierarchicalPath)

    roots[0].visit(visit)
    arrays = {k.removeprefix(TOP + "."): v for k, v in declarations.items() if k in written}
    return arrays, sl.__version__


def receipt_path(paths):
    if "resources" in paths:
        if paths["resources"] in (paths.get("calibration"), paths.get("verification"), paths.get("ppa")):
            raise ValueError("Use a separate paths.resources directory")
        return paths["resources"] / "resources.json"
    if "calibration" in paths:
        return paths["calibration"].with_name(paths["calibration"].name + "-resources") / "resources.json"
    raise ValueError("Set paths.resources to a separate output directory")


def validate_receipt(path, inputs, limit):
    record = json.loads(path.read_text())
    if record["rtl_files_sha256"] != inputs or record["summary"] != assess(record["arrays"], limit):
        raise ValueError("Changed source, inventory or budget. Select a new paths.resources directory.")
    return record


def preflight(config, paths, *, read_only=False):
    """Emit an immutable receipt. Reused receipts are checked against source and budget."""
    path = receipt_path(paths)
    if read_only and not path.exists():
        return {"status": "not_run"}
    limit = budget(config)
    if "dsc_source" not in paths:
        raise ValueError("Set paths.dsc_source to the pinned DSC source directory")
    source = paths["dsc_source"]
    inputs = rtl_hashes(source)
    if read_only:
        record = validate_receipt(path, inputs, limit)
    else:
        arrays, version = scan(source)
        if rtl_hashes(source) != inputs:
            raise ValueError("RTL changed during the resource check")
        record = {
            "pyslang": version,
            "rtl_files_sha256": inputs,
            "arrays": arrays,
            "summary": assess(arrays, limit),
        }
        path.parent.mkdir(parents=True, exist_ok=True)
        if path.exists():
            saved = validate_receipt(path, inputs, limit)
            if saved["summary"] != record["summary"] or saved["pyslang"] != version:
                raise ValueError("Changed Slang version or result. Select a new paths.resources directory.")
        else:
            with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
                new = Path(tmp) / "resources.json"
                new.write_text(json.dumps(record, ensure_ascii=False, indent=2) + "\n")
                path.hardlink_to(new)
    return dict(
        record["summary"], source="slang_rtl", pyslang=record["pyslang"], report=str(path), status="completed"
    )


def resource_status(config, paths):
    try:
        return preflight(config, paths, read_only=True)
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as exc:
        return {"status": "stale", "error": str(exc)}
