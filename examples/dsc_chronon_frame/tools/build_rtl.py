"""Build the pinned RTL and the optional controller counterexample with Verilator."""
import argparse
import json
from pathlib import Path
import subprocess
import time

from source_tree import DSC_REVISION, MANIFEST, require_sources
from verify_frames import digest


ROOT = Path(__file__).resolve().parents[1]


def run(command, log, cwd=None):
    with log.open("w") as output:
        result = subprocess.run(command, cwd=cwd, stdout=output, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f"Command failed with code {result.returncode}: {log}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path, help="pinned dsce_rtl_cmodel checkout")
    parser.add_argument("output", type=Path, help="new build directory")
    parser.add_argument("--kind", choices=("frame", "pqr", "controller", "counterexample"), default="frame")
    parser.add_argument("--verilator", default="verilator")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--module-probes", action="store_true", help="expose module ports for read-only VPI sampling")
    parser.add_argument("--coverage", action="store_true", help="capture RTL line and expression coverage")
    args = parser.parse_args()
    if args.module_probes and args.kind != "frame":
        parser.error("module probes require the frame target")
    if args.coverage and args.kind != "frame":
        parser.error("coverage requires the frame target")
    source, out = args.source.resolve(), args.output.resolve()
    require_sources(source, ("rtl",))
    out.mkdir(parents=True)
    rtl = source / "rtl"
    verification = ROOT / "verification"
    argv = [args.verilator, "--cc", "--exe", "--build", "-j", str(args.jobs),
            "--Mdir", out, "-O1", "-Wno-fatal", "-CFLAGS", "-std=c++17",
            "-CFLAGS", f'-I"{ROOT / "include"}"']
    if args.module_probes:
        argv += ["--vpi", "--public-flat-rw", "-CFLAGS", "-DDSC_MODULE_PROBES"]
    if args.coverage:
        argv += ["--coverage-line", "--coverage-expr"]
    if args.kind == "frame":
        argv += ["--top-module", "dsce_frame_top", "-I.", "-f", "files.f",
                 verification / "full_frame_verilator.cpp"]
        executable = "Vdsce_frame_top"
    elif args.kind == "pqr":
        argv += ["--top-module", "dsce_pred_quant_recon", "dsce_types_pkg.sv", "dsce_math_pkg.sv",
                 "dsce_pred_quant_recon.sv", verification / "pqr_packed_verilator.cpp"]
        executable = "Vdsce_pred_quant_recon"
    else:
        design = rtl / "dsce_slice_ctrl.sv"
        if args.kind == "counterexample":
            mutant = out / "extra-load-dsce_slice_ctrl.sv"
            patch = ROOT.parent / "dsc_slice_cycle/extra-load.patch"
            run(["patch", "-s", "-o", mutant, design, patch], out / "patch.log")
            design = mutant
        argv += ["--top-module", "slice_port_tb", rtl / "dsce_types_pkg.sv", design,
                 verification / "slice_port_tb.sv", verification / "slice_verilator.cpp"]
        executable = "Vslice_port_tb"
    start = time.monotonic()
    run(argv, out / "build.log", rtl)
    seconds = round(time.monotonic() - start, 3)
    if args.kind == "frame":
        require_sources(source, ("rtl",))
        files = json.loads(MANIFEST.read_text())["files_sha256"]
        receipt = {
            "top": "dsce_frame_top", "revision": DSC_REVISION,
            "rtl_files_sha256": {k: v for k, v in files.items() if k.startswith("rtl/")},
            "binary_sha256": digest(out / executable),
            "driver_sha256": digest(verification / "full_frame_verilator.cpp"),
            "verilator": subprocess.check_output([args.verilator, "--version"], text=True).strip(),
            "arguments": list(map(str, argv)), "module_probes": args.module_probes,
            "coverage": args.coverage,
            "seconds": seconds,
        }
        (out / "rtl-build.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(out / executable)


if __name__ == "__main__":
    main()
