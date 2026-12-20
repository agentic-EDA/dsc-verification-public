"""Factor repeated identical signed /3 and %3 RTLIL cells only for techmap.
Use exact original operators and original operands. Expand the mapped cells before ABC.
"""

import collections
import json
import re
from pathlib import Path

d = Path("results/dsce_top")
s = (d / "boundary.il").read_text()


def capture(m):
    k, b = m.groups()
    param = {a: int(v) for a, v in re.findall(r"^    parameter \\(\w+) (\d+)$", b, re.M)}
    conn = dict(re.findall(r"^    connect \\([ABY]) (.*)$", b, re.M))
    if param == dict(A_WIDTH=32, A_SIGNED=1, B_WIDTH=3, B_SIGNED=1, Y_WIDTH=32) and conn["B"] == "3'011":
        a = conn["A"].split("  #")[0]
        assert k not in pairs[a]
        pairs[a][k] = (conn["Y"].split("  #")[0], m.group(0))


pairs = collections.defaultdict(dict)
for m in re.finditer(r"^  cell \$(div|mod) [^\n]*\n(.*?)^  end\n", s, re.S | re.M):
    capture(m)
ops = [(a, p) for a, p in pairs.items() if set(p) == {"div", "mod"}]
assert len(ops) == 97
bindings = []
for i, (a, p) in enumerate(ops):
    for v, old in p.values():
        assert s.count(old) == 1
    name = "pair%03d" % i
    new = f"""  cell \\pair_div_mod \\{name}
    connect \\A {a}
    connect \\D {p["div"][0]}
    connect \\M {p["mod"][0]}
  end
"""
    s = s.replace(p["div"][1], new).replace(p["mod"][1], "")
    bindings.append(dict(name=name, operand=a, quotient=p["div"][0], remainder=p["mod"][0]))
(d / "pair_bindings.json").write_text(json.dumps(bindings, indent=2) + "\n")
(d / "part.il").write_text(s)
wrapper = """module \\pair_div_mod
  wire width 32 input 1 \\A
  wire width 32 output 2 \\D
  wire width 32 output 3 \\M
"""
for op, out in [("div", "D"), ("mod", "M")]:
    raw = ops[0][1][op][1]
    params = raw.split("\n", 1)[1].split("    connect \\A")[0]
    wrapper += f"""  cell ${op} \\op_{op}
{params}    connect \\A \\A
    connect \\B 3'011
    connect \\Y \\{out}
  end
""".replace("\\$", "$")
(d / "pair.il").write_text(wrapper + "end\n")
