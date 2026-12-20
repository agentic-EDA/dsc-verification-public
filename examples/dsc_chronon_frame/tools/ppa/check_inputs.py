"""Verify the DSC release inputs, selected ASAP7 files, and clock against frozen data."""

import hashlib
import json
import re
import shutil
import sys
from pathlib import Path


def digest(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


root = Path("input")
root.mkdir(exist_ok=True)
src = json.loads(Path("source_manifest.json").read_text())
files = {k: v for k, v in src["files_sha256"].items() if k.startswith("rtl/")}
assert len(files) == 22
files["constraints/fhd60.sdc"] = Path("constraint.sha256").read_text().strip()
for k, v in files.items():
    out = root / Path(k).name
    if len(sys.argv) > 1:
        p = Path(sys.argv[1]) / k
        assert digest(p) == v, k
        if not out.exists():
            shutil.copyfile(p, out)
    assert digest(out) == v, k
assert re.search(
    r"^create_clock -name core_clk -period 4\.000 \[get_ports clk\]", (root / "fhd60.sdc").read_text(), re.M
)
libs = dict(line.split() for line in Path("library.hashes").read_text().splitlines())
assert len(libs) == 5 and set(libs) == set(map(str, Path("lib").glob("*.lib")))
for k, v in libs.items():
    assert digest(k) == v, k
    lib = Path(k).read_text()
    assert re.search(r'\btime_unit\s*:\s*"1ps"', lib)
    assert re.search(r"\bnom_voltage\s*:\s*0\.7\s*;", lib) and re.search(
        r"\bnom_temperature\s*:\s*25\s*;", lib
    )
print(
    "PASS",
    src["dsce_rtl_cmodel_revision"],
    len(files) - 1,
    "RTL inputs, FHD60 4ns,",
    len(libs),
    "ASAP7 TT 0.7V 25C libraries",
)
