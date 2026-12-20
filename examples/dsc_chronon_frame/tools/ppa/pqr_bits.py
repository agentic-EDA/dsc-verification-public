"""Check which PQR outputs are computed vs wired through. All ports have the same 0 ps I/O budget."""

import collections
import re

from extract import F, js, pqr, write
from fields import decode

m = (F / pqr / "mapped.v").read_text()
assign = [x for x in m.splitlines() if x.startswith("  assign ")]
assert len(assign) == 1
l, r = assign[0][9:-1].split(" = ")
assert l.replace("result", "request") == r
feed = set()
for hi, lo in re.findall(r"result\[(\d+):(\d+)\]", l):
    feed.update(range(int(lo), int(hi) + 1))
active = set(range(31872)) - feed
driven = [int(i) for i in re.findall(r"\.Y\(result\[(\d+)\]\)", m)]
assert set(driven) == active and len(driven) == len(active)
b = js(F / pqr / "baseline.json")
assert b["max"]["violating_endpoints"] == len(active)
groups = collections.Counter(decode(f"result[{i}]").split("[")[0] for i in active)
print(
    "PQR wires through",
    len(feed),
    "computed outputs",
    len(active),
    "max-delay violations",
    b["max"]["violating_endpoints"],
    dict(groups),
)
write(
    F / pqr / "output_bits.json",
    dict(
        feedthrough=len(feed),
        computed=len(active),
        computed_by_field=groups,
        connection=assign[0].strip(),
        violations=b["max"]["violating_endpoints"],
    ),
)
