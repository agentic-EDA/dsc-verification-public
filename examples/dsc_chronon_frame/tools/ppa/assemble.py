"""Connect separately mapped cores to the mapped shell. Export only cut RAM ports."""

import json
import re
from pathlib import Path

root = Path("results")
d = Path("fixed/dsce_frame_top")
d.mkdir(exist_ok=True)
s = (Path("fixed/shell/mapped.v")).read_text()
cuts = json.loads((root / "dsce_top/cuts.json").read_text())
pins = {name: (io, n) for m in cuts for name, (io, n) in m["ports"].items()}


def join(s, decls):
    pos = s.index(");", s.index("module dsce_frame_top("))
    return (
        s[:pos]
        + ", "
        + ", ".join(decls)
        + ");\n"
        + "\n".join(f"  {io} [{n - 1}:0] {name};" for name, (io, n) in decls.items())
        + "\n"
        + s[pos + 2 :]
    )


pinout = {}
for i in range(2):
    m = re.search(r"  dsce_top #\((.*?)\n  \) \\encoders\[" + str(i) + r"\].u_core  \(\n", s, re.S)
    assert m
    params = {k: int(v, 2) for k, v in re.findall(r"\.(\w+)\(32'b([01]+)\)", m[1])}
    assert [params[k] for k in ["MAX_WIDTH", "MAX_HEIGHT", "OUTPUT_CAPACITY", "OUTPUT_FIFO_BYTES"]] == [
        512,
        24,
        131072,
        4096,
    ], params
    ports = [f"    .{p}(core{i}_{p}),\n" for p in pins]
    s = s[: m.start()] + f"  dsce_top core{i} (\n" + "".join(ports) + s[m.end() :]
    pinout.update({f"core{i}_{n}": desc for n, desc in pins.items()})
(d / "wrapper.v").write_text(join(s, pinout))
print("two encoders,", len(pinout), "memory pin groups")
