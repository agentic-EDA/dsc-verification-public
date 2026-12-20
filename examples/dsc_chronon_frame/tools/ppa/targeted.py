"""Print additional paths from the same mapped single-core design, no changes to the timing constraints."""

import sys
from pathlib import Path

from extract import F, core, endpoints, registers, write
from fields import decode

d = F / core
tcl = Path("report.tcl").read_text().split("foreach mode")[0]
r = registers(core)


def pins(names, suffix):
    return "[get_pins {" + " ".join(k + "/" + suffix for k in names) + "}]"


lsb = [k for k, v in r.items() if v == "bp_x[0]"]
group = [k for k, v in r.items() if "u_bp.decisions[3]" in v]
mid = [k for k, v in r.items() if "work_q.s.maxMidError[2]" in decode(v)]
res = [k for k, v in r.items() if "work_q.s.quantizedResidual[" in decode(v)]
assert len(lsb) == 1 and len(group) == 4 and mid and res
blocks = [("mid_error", [], mid), ("residual", [], res), ("bp_low", lsb, group)]
tcl += "\n"
for tag, start, end in blocks:
    tcl += 'puts "QUERY ' + tag + '"\nflush stdout\n'
    arg = ("-from " + pins(start, "Q") if start else "") + " -to " + pins(end, "D")
    tcl += f"report_checks {arg} -group_path_count 3 -endpoint_path_count 1 -path_delay max -digits 4 -format summary -no_line_splits\n"
    tcl += f"report_checks {arg} -group_path_count 1 -endpoint_path_count 1 -path_delay max -digits 4 -format full -fields {{net slew fanout capacitance}} -no_line_splits > $dir/detail_{tag}.rpt\n"
tcl += 'puts "TARGETS_COMPLETE"\nexit\n'
(d / "probes.tcl").write_text(tcl)
if len(sys.argv) > 1:
    s = (d / "probes.rpt").read_text()
    assert "TARGETS_COMPLETE" in s and "CONSTRAINT_CHECK 1" in s
    out = {}
    for tag, _, _ in blocks:
        block = s.split("QUERY " + tag)[1].split("QUERY")[0]
        out[tag] = endpoints(core, block)
        assert out[tag], block[:400]
    print(out)
    write(d / "paths_by_signal.json", out)
