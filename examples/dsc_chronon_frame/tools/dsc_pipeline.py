"""One local DSC qualification run, used by both DSH and unattended scripts."""

import fcntl
import json
import math
import time
from pathlib import Path

import dsc_ppa as ppa
import dsc_qualification as q
from dsc_resources import (
    budget,
    inventory_from_yosys,
    preflight,
    receipt_path,
    resource_status,
)

BUNDLE = Path(__file__).resolve().parents[1] / "evidence/ppa"
LIMITS = {
    "cell_area_budget_um2": "cell_area_um2",
    "estimated_power_budget_mw": "vectorless_mW",
}
STAGES = {
    "resources": "存储预检",
    "calibrate": "项目 C 校准",
    "verify": "逐拍对照",
    "ppa": "时序与 PPA",
}
ORIGINS = {"run": "本次执行", "reuse": "复核已有记录", "baseline": "复算仓库基线"}
ERRORS = (
    OSError,
    ValueError,
    TypeError,
    KeyError,
    AttributeError,
    IndexError,
    RuntimeError,
    OverflowError,
)


def directory(paths):
    if "pipeline" in paths:
        return paths["pipeline"]
    path = paths["verification"]
    return path.with_name(path.name + "-pipeline")


def settings(config):
    mode = config.get("ppa_mode", "run")
    ppa.require(mode in ("run", "baseline"), "ppa_mode must be run or baseline")
    limits = {}
    for key in LIMITS:
        if key in config:
            value = config[key]
            ppa.require(
                type(value) in (float, int) and math.isfinite(value) and value > 0,
                f"{key} must be a finite positive number",
            )
            limits[key] = value
    return dict(ppa_mode=mode, storage_budget_bytes=budget(config), **limits)


def baseline(config, inputs):
    """Explicit offline comparison. Never substitute this for failed EDA tools."""
    from verify_ppa_baseline import check_evidence

    result = check_evidence(BUNDLE)
    path = BUNDLE / "measurement.json"
    previous = q.read_json(path)
    for k in ("revision", "clock_sha256"):
        ppa.require(
            previous["inputs"][k] == inputs[k],
            f"Baseline differs from verified design: {k}",
        )
    # snapshot() has already checked the actual contents of all 22 pinned RTL files.
    result["resources"] = inventory_from_yosys(
        BUNDLE / "fixed" / ppa.FRAME / "memories.json",
        budget(config),
        q.read_json(BUNDLE / "fixed/baseline.json")["rows"][-1],
    )
    return dict(result, status="completed", report=str(path))


def evaluate(config, paths, inputs, origin, *, read_only=False):
    if origin == "baseline":
        result = baseline(config, inputs)
    else:
        if origin == "run" and not read_only:
            run = ppa.evaluate_ppa(config, paths)
            if run["status"] != "completed":
                reason = run.get("error") or f"PPA {run['status']}"
                raise ValueError(f"{reason}. See {run['report']}" if "report" in run else reason)
        result = ppa.ppa_summary(config, paths)
    ppa.require(
        result["status"] == "completed",
        result.get("error") or f"PPA {result['status']}",
    )
    from verify_ppa_baseline import check_measurements

    fixed = (BUNDLE if origin == "baseline" else paths["ppa"] / "run") / "fixed"
    top = (
        q.read_json(fixed / "baseline.json")["rows"][-1]
        if origin == "baseline"
        else check_measurements(fixed)[-1]
    )
    result["hold_slack_ns"] = top["min"]["worst_slack_ps"] / 1000
    result["setup_tns_ns"] = top["max"]["tns_ps"] / 1000
    result["hold_tns_ns"] = top["min"]["tns_ps"] / 1000
    resources = result.pop("resources")
    early = resource_status(config, paths)
    ppa.require(
        early["status"] == "completed" and early["shape_sha256"] == resources["shape_sha256"],
        "Preflight and Yosys inventories are missing or inconsistent",
    )
    resources.update(slang_shapes_matched=True, preflight_report=early["report"])
    ppa.require(inputs == ppa.snapshot(config, paths), "Verification changed during PPA")
    return result, resources


def assessment(measured, memory, options):
    """Test each documented limit independently. No default area or power ceilings."""
    limits = {}
    for key, metric in LIMITS.items():
        value, limit = measured[metric], options.get(key)
        ppa.require(
            type(value) in (float, int) and math.isfinite(value) and value >= 0,
            f"Invalid {metric}",
        )
        limits[metric] = {
            "limit": limit,
            "status": "not_configured"
            if limit is None
            else ("exceeded" if value > limit else "within_budget"),
        }
    failed = []
    if not measured["timing_met"]:
        failed.append("timing")
    if memory["budget_status"] == "exceeded":
        failed.append("storage")
    failed.extend(key for key, row in limits.items() if row["status"] == "exceeded")
    missing = [key for key, row in limits.items() if row["status"] == "not_configured"]
    if memory["budget_met"] is None:
        missing.append("storage")
    return dict(
        verdict="failed" if failed else ("undetermined" if missing else "passed"),
        failed=failed,
        undetermined=missing,
        timing_met=measured["timing_met"],
        storage=memory["budget_status"],
        **limits,
        physical_implementation="not_evaluated",
    )


def campaign_scope(paths):
    root = paths["campaign"]
    seal = q.read_json(root / "freeze.json")
    source = q.read_json(root / "source/source-ck.json")
    claims = q.read_json(paths["catalog"])["fm_claims"]
    executed = {x["checkpoint_id"] for x in claims.values()}
    ppa.require(len(executed) == len(claims) and executed <= source.keys(), "Unbound campaign checks")
    return {
        "source": len(source),
        "deferred": len(source) - len(executed),
        "project_c": sum(c["layer"] == "L1" for c in claims.values()),
        "port": sum(c["layer"] == "L2" for c in claims.values()),
        "both": sum(c["layer"] == "L1+L2" for c in claims.values()),
        "components": sum(len(c.get("members", [None])) for c in claims.values()),
        "corrected": sum("correction" in c for c in claims.values()),
        "draft": seal["draft"],
        "freeze_sha256": q.digest(root / "freeze.json"),
    }


def markdown(r):
    lines = ["# DSC 自动验收结果", ""]
    if r["status"] == "completed":
        a, p, m = r["assessment"], r["ppa"], r["resources"]
        c, v = r["stages"]["calibrate"], r["stages"]["verify"]
        timing = "达标" if p["timing_met"] else "未达标"
        source = {
            "run": "本次使用 Yosys、ABC 和 OpenSTA 重新评估整帧顶层。",
            "reuse": "本次核对了同一轮验证对应的 Yosys 和 OpenSTA 原始报告。",
            "baseline": "本次复算仓库中同版 RTL 的整帧基线，沿用基线测量值。",
        }[r["stages"]["ppa"]["origin"]]
        lines += [
            f"**功能验证通过，{p['target_MHz']} MHz 时序{timing}。**",
            "",
            (
                f"项目 C 校准通过 {c['cases']} 帧。另用 {v['cases']} 帧对照原 RTL，"
                f"共 {v['cycles']:,} 拍，{v['checks']} 条 CK 全部通过。"
            ),
            "",
        ]
        if "campaign" in r:
            scope = r["campaign"]
            lines += [
                (
                    f"本批共 {scope['source']} 条 CK。"
                    f"第 {scope['draft']} 版计划通过独立审计。"
                    f"其中 {scope['project_c']} 条仅检查项目 C 输出，{scope['port']} 条仅检查 RTL 端口，"
                    f"{scope['both']} 条同时检查两层。共 {scope['components']} 项可执行检查。"
                    f"其中 {scope['corrected']} 条 CK 按修订版验收，原文另列。"
                    f"另有 {scope['deferred']} 条暂缓，未计入通过数。"
                ),
                "",
            ]
        lines += [
            "## 时序、面积与功耗",
            "",
            source,
            (
                f"最差建立时间裕量为 {p['setup_slack_ns']:.3f} ns，违例端点 {p['setup_violations']:,} 个。"
                f"最差保持时间裕量为 {p['hold_slack_ns']:.3f} ns，违例端点 {p['hold_violations']:,} 个。"
            ),
            f"最慢路径为 `{' → '.join(p['path'])}`。",
            "",
        ]
        for field, name, unit in (
            ("cell_area_um2", "标准单元面积", "µm²"),
            ("vectorless_mW", "估算功耗", "mW"),
        ):
            row = a[field]
            note = (
                "未配置预算"
                if row["limit"] is None
                else (("超过" if row["status"] == "exceeded" else "未超过") + f"预算 {row['limit']:g} {unit}")
            )
            lines.append(f"- {name}为 {p[field]:,.3f} {unit}，{note}。")
        lines += [
            "",
            "以上面积和功耗不含大容量存储宏、时钟树和实际布线，未评估物理实现。",
            "",
            "## 存储需求",
            "",
            f"Slang 与 Yosys 对 {m['large_arrays']} 个大数组的统计一致。",
            "",
        ]
    else:
        if r["functionality"] == "passed":
            lines.append("两层功能验证已通过。")
        lines += [f"流程停在{STAGES.get(r['stage'], '配置检查')}。{r['error']}", ""]
    storage = r.get("resources", {})
    if storage and not storage["capacity_warning"]:
        lines += [f"- 大数组共占 {storage['large_array_kib']:.2f} KiB。"]
    lines += [f"- {s}" for s in storage.get("messages", [])]
    lines += [
        "",
        "## 执行记录",
        "",
        "| 步骤 | 方式 | 本次耗时（秒） | 证据 |",
        "| --- | --- | ---: | --- |",
    ]
    for key, step in r["stages"].items():
        lines.append(
            f"| {STAGES[key]} | {ORIGINS[step['origin']]} | {step['seconds']:.3f} | `{step['report']}` |"
        )
    label = "以上验收步骤" if "campaign" in r else "本次"
    lines += ["", f"{label}共耗时 {r['seconds']:.3f} 秒。", ""]
    return "\n".join(lines)


def write(path, value):
    temp = path.with_suffix(path.suffix + ".tmp")
    temp.write_text(value, encoding="utf-8")
    temp.replace(path)


def execute(config, paths, jobs, root):
    start = time.monotonic()
    file = root / f"run-{time.time_ns()}.json"
    r = {
        "action": "pipeline",
        "status": "running",
        "stage": "config",
        "started": ppa.stamp(),
        "report": str(file),
        "markdown": str(file.with_suffix(".md")),
        "stages": {},
        "functionality": "not_evaluated",
    }

    def begin(stage):
        r["stage"] = stage
        write(file, json.dumps(r, ensure_ascii=False, indent=2))
        return time.monotonic()

    def done(origin, source, **counts):
        r["stages"][r["stage"]] = dict(
            origin=origin,
            report=str(source),
            seconds=round(time.monotonic() - tick, 3),
            **counts,
        )

    try:
        r["settings"] = opts = settings(config)
        outputs = [
            root,
            paths["calibration"],
            paths["verification"],
            receipt_path(paths).parent,
        ]
        if opts["ppa_mode"] == "run":
            ppa.require("ppa" in paths, "Set paths.ppa for a new run or explicitly select ppa_mode=baseline")
            outputs.append(paths["ppa"])
        ppa.require(len(set(outputs)) == len(outputs), "Use distinct output directories")
        tick = begin("resources")
        r["resources"] = memory = preflight(config, paths)
        q.emit_resource_warning(memory)
        done("run", memory["report"])
        tick = begin("calibrate")
        existing = paths["calibration"].exists()
        if not existing:
            res = q.calibrate(config, paths, jobs, storage=memory)
            if res["status"] != "passed":
                if not res.get("error") and not any(row.get("error") for row in res.get("failures", [])):
                    r["functionality"] = "failed"
                raise ValueError(res.get("error") or f"Calibration failed. See {res['report']}")
        cal, calibration, _ = q.read_gate(config, paths)
        done("reuse" if existing else "run", cal, cases=len(calibration["cases"]))
        tick = begin("verify")
        existing = paths["verification"].exists()
        if not existing:
            res = q.verify(config, paths, jobs)
            if res["status"] != "passed":
                if res["status"] == "failed" and not res.get("error"):
                    r["functionality"] = "failed"
                raise ValueError(res.get("error") or f"Verification failed. See {res['report']}")
        r["inputs"] = inputs = ppa.snapshot(config, paths)
        if "campaign" in paths:
            r["campaign"] = campaign_scope(paths)
        done(
            "reuse" if existing else "run",
            paths["verification"] / "verification.json",
            cases=inputs["cases"],
            cycles=inputs["cycles"],
            checks=inputs["checks"],
        )
        r["functionality"] = "passed"
        tick = begin("ppa")
        origin = opts["ppa_mode"]
        if origin == "run" and paths["ppa"].exists():
            origin = "reuse"
        measured, memory = evaluate(config, paths, inputs, origin)
        r["assessment"] = assessment(measured, memory, opts)
        r.update(ppa=measured, resources=memory, status="completed")
        done(origin, measured["report"])
        r["stage"] = "done"
    except ERRORS as exc:
        r.update(
            status="failed" if r["functionality"] == "failed" else "blocked",
            error=str(exc),
        )
    r.update(seconds=round(time.monotonic() - start, 3), ended=ppa.stamp())
    write(Path(r["markdown"]), markdown(r))
    write(file, json.dumps(r, indent=2, ensure_ascii=False) + "\n")
    return r


def pipeline(config, paths, jobs):
    root = directory(paths)
    ppa.require(
        root not in [path for key, path in paths.items() if key != "pipeline"],
        "Use a separate paths.pipeline directory",
    )
    root.mkdir(parents=True, exist_ok=True)
    with (root / ".lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return execute(config, paths, jobs, root)


def latest(config, paths):
    """Revalidate a completed invocation on report. Never launch a simulator or EDA tool."""
    root = directory(paths)
    file = max(root.glob("run-*.json"), default=None)
    if file is None:
        return None
    try:
        r = q.read_json(file)
        if r["status"] == "running":
            with (root / ".lock").open("r") as lock:
                try:
                    fcntl.flock(lock, fcntl.LOCK_SH | fcntl.LOCK_NB)
                except BlockingIOError:
                    pass
                else:
                    r = q.read_json(file)
                    if r["status"] == "running":
                        r["status"] = "interrupted"
        if r["status"] == "completed":
            origin = r["stages"]["ppa"]["origin"]
            ppa.require(
                origin in ORIGINS and (origin == "baseline") == (r["settings"]["ppa_mode"] == "baseline"),
                "Inconsistent PPA origin",
            )
            ppa.require(
                r["settings"] == settings(config) and r["inputs"] == ppa.snapshot(config, paths),
                "Pipeline inputs or limits changed",
            )
            if "campaign" in paths:
                ppa.require(r.get("campaign") == campaign_scope(paths), "Changed campaign scope")
            p, m = evaluate(config, paths, r["inputs"], r["stages"]["ppa"]["origin"], read_only=True)
            v = r["stages"]["verify"]
            ppa.require(
                r["stage"] == "done"
                and r["functionality"] == "passed"
                and r["stages"]["calibrate"]["cases"] == len(config["calibration_cases"])
                and all(v[k] == r["inputs"][k] for k in ("cases", "cycles", "checks"))
                and r["report"] == str(file)
                and r["markdown"] == str(file.with_suffix(".md"))
                and r["ppa"] == p
                and r["resources"] == m
                and r["assessment"] == assessment(p, m, r["settings"]),
                "Pipeline results changed",
            )
            ppa.require(
                file.with_suffix(".md").read_text(encoding="utf-8") == markdown(r), "Changed pipeline report"
            )
        return {k: v for k, v in r.items() if k not in ("inputs", "settings", "resources")}
    except ERRORS as exc:
        return {"status": "stale", "report": str(file), "error": str(exc)}
