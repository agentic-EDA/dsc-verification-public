"""Prepare a DSC storage check or saved-plan pipeline."""

import argparse
import hashlib
import json
from pathlib import Path

from dsc_pipeline import settings

ROOT = Path(__file__).resolve().parents[1]


def prepare_simulation(cli, args, config, output):
    template = config["paths"]
    paths = {
        "dsc_source": args.source,
        "inputs": args.inputs,
        "model": args.work / template["model"],
        "yaml": args.work / template["yaml"],
        "rtl": args.rtl or args.work / template["rtl"],
    }
    # The plan and catalog live in the repository, even if --work points outside it.
    for key in ("catalog", "plan"):
        paths[key] = ROOT / Path(template[key]).relative_to("..")
    if args.saved_tail:
        recorded = ROOT / "evidence/dsh-multi"
        receipt = json.loads((recorded / "results.json").read_text())
        config["group"] = "saved-tail"
        for key, name, expected in (
            ("plan", "module-tests.json", receipt["plan_sha256"]),
            ("catalog", "catalog.json", receipt["replay"]["catalog_sha256"]),
        ):
            paths[key] = recorded / name
            if hashlib.sha256(paths[key].read_bytes()).hexdigest() != expected:
                cli.error(f"Saved {key} differs from the recorded experiment")
    if args.saved_tail or args.tail_panel:
        from dsc_qualification import case_catalog

        cases = case_catalog(args.inputs)
        if not all((f"tail{i}", j) in cases for i in range(1, 5) for j in (0, 1)):
            cli.error("The tail experiment needs both frames of tail1..4. Extract "
                      "evidence/dsh-multi/tail-vectors.tar.gz after the original vectors.")
    if args.ppa_lib:
        paths["ppa_lib"] = args.ppa_lib
    outputs = ["resources", "calibration", "verification", "pipeline"]
    if not args.baseline:
        outputs.append("ppa")
    config["paths"] = {k: str(v.resolve(strict=True)) for k, v in paths.items()}
    config["paths"].update({key: f"{output.stem}/{key}" for key in outputs})


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--source", type=Path, required=True, help="Pinned dsce_rtl_cmodel directory")
    cli.add_argument("--inputs", type=Path, help="Directory containing cases.json (required for simulation)")
    cli.add_argument(
        "--work", type=Path, default=ROOT / "work", help="Prepared Chronon build and AST directory"
    )
    cli.add_argument("--rtl", type=Path, help="Vdsce_frame_top built with --module-probes")
    cli.add_argument(
        "--output", type=Path, required=True, help="New JSON file; sibling directory stores outputs"
    )
    mode = cli.add_mutually_exclusive_group(required=True)
    mode.add_argument(
        "--resources-only", action="store_true", help="Only prepare the pre-simulation RTL storage check"
    )
    mode.add_argument("--ppa-lib", type=Path, help="Five uncompressed ASAP7 cell libraries")
    mode.add_argument("--baseline", action="store_true", help="Only recheck archived PPA, no EDA launch")
    cli.add_argument("--storage-budget-bytes", type=int)
    cli.add_argument("--cell-area-budget-um2", type=float)
    cli.add_argument("--estimated-power-budget-mw", type=float)
    cli.add_argument("--saved-tail", action="store_true", help="Replay the recorded tail plan via pipeline")
    args = cli.parse_args()
    config = json.loads((ROOT / "config/pi.example.json").read_text())
    config = {k: config[k] for k in ("group", "jobs", "calibration_cases", "paths")}
    config["ppa_mode"] = "baseline" if args.baseline else "run"
    for key in ("storage_budget_bytes", "cell_area_budget_um2", "estimated_power_budget_mw"):
        if getattr(args, key) is not None:
            config[key] = getattr(args, key)
    try:
        settings(config)
        output = args.output.absolute()
        if output.suffix != ".json" or output.with_suffix("").exists():
            cli.error("Choose a new .json name and a free output directory of the same stem")
        if args.resources_only:
            if (
                args.saved_tail
                or args.cell_area_budget_um2 is not None
                or args.estimated_power_budget_mw is not None
            ):
                cli.error("--resources-only uses the RTL source and optional storage budget only")
            config = {
                "paths": {
                    "dsc_source": str(args.source.resolve(strict=True)),
                    "resources": f"{output.stem}/resources",
                }
            }
            if args.storage_budget_bytes is not None:
                config["storage_budget_bytes"] = args.storage_budget_bytes
        else:
            if not args.inputs:
                cli.error("--inputs is required for simulation")
            prepare_simulation(cli, args, config, output)
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open("x", encoding="utf-8") as f:
            json.dump(config, f, ensure_ascii=False, indent=2)
            f.write("\n")
    except (ValueError, OSError) as exc:
        cli.error(str(exc))
    print(output)


if __name__ == "__main__":
    main()
