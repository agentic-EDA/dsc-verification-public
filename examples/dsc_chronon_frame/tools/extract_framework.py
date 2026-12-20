"""Elaborate pinned DSC RTL and generate the Chronon framework and FM-Agent inputs."""
import argparse
import json
from pathlib import Path
import subprocess

from source_tree import require_sources
from generate_chronon import write_outputs
from input_ast import extract_all


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path, help="pinned dsce_rtl_cmodel checkout")
    parser.add_argument("output", type=Path)
    parser.add_argument("--slang", default="slang")
    args = parser.parse_args()
    source, out = args.source.resolve(), args.output.resolve()
    require_sources(source, ("rtl",))
    if "/" in args.slang:
        args.slang = str(Path(args.slang).resolve())
    out.mkdir(parents=True)
    rtl = source / "rtl"
    for top in ("dsce_slice_ctrl", "dsce_frame_top"):
        ast = out / (top + ".json")
        with (out / (top + ".slang.log")).open("w") as log:
            subprocess.run([args.slang, "-I.", "-f", "files.f", "--top", top, "--ast-json", ast,
                            "--ast-json-detailed-types", "--ast-json-source-info"],
                           cwd=rtl, stdout=log, stderr=subprocess.STDOUT, check=True)
    audit = write_outputs(out / "dsce_frame_top.json", out / "dsce_slice_ctrl.json", out / "generated")
    inputs = out / "module-ast"
    inputs.mkdir()
    spans = extract_all(out / "dsce_frame_top.json", inputs)
    if len(spans) != audit["module_definitions"]:
        raise RuntimeError("module AST inventory disagrees with the hierarchy")
    print(json.dumps({"module_definitions": len(spans), "instances": len(audit["instances"])}, indent=2))


if __name__ == "__main__":
    main()
