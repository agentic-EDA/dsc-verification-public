"""Recompute all named fields for the longest path inputs with Slang."""

import re
import subprocess
import sys
from pathlib import Path

from fields import decode

ports = sys.argv[1:] or ["request[19361]", "result[24417]"]
d = Path("fixed/layout")
d.mkdir(exist_ok=True)
bindings = []
for i, p in enumerate(ports):
    m = re.search(r"(work_q|request|result|cfg_payload|cfg)\[(\d+)\]$", p)
    if not m:
        continue
    f = decode(m[0])
    if f == m[0]:
        continue
    expr = f[f.index(".") :]
    t = "cfg" if m[1].startswith("cfg") else "work"
    bindings.append((f, t, expr, int(m[2])))
assert bindings
text = (
    "module layout_probe (input dsce_types_pkg::work_t work, input dsce_types_pkg::cfg_t cfg, "
    + ", ".join(f"output logic y{i}" for i in range(len(bindings)))
    + ");\n"
)
for i, (_, t, expr, _) in enumerate(bindings):
    text += f"assign y{i} = {t}{expr};\n"
(d / "layout_probe.sv").write_text(text + "endmodule\n")
cmd = "read_slang --top layout_probe input/dsce_types_pkg.sv fixed/layout/layout_probe.sv; write_verilog -noattr fixed/layout/ports.v"
with (d / "probe.log").open("w") as log:
    subprocess.run(
        ["yosys", "-Q", "-m", "slang", "-p", cmd], check=True, stdout=log, stderr=subprocess.STDOUT
    )
v = (d / "ports.v").read_text()
lines = []
for i, (f, t, _, idx) in enumerate(bindings):
    needle = f"assign y{i} = {t}[{idx}];"
    assert needle in v, needle
    lines.append(f"PASS {t}[{idx}] = {f}")
(d / "checked.txt").write_text("\n".join(lines) + "\n")
print(*lines, sep="\n")
