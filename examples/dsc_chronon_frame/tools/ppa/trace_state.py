"""Trace single wires in the post-mapping netlist from work_q to canonical Q names."""

import collections
import re

from extract import F, core, registers, write


def bits(expr):
    for t in expr.strip(" {};\n").split(", "):
        n = re.fullmatch(r"([0-9]+)'b([01xz]+)", t)
        if n:
            assert len(n[2]) == int(n[1])
            yield from n[2]
            continue
        m = re.fullmatch(r"(.+?)\s*\[(\d+)(?::(\d+))?\]", t)
        if m:
            a = int(m[2])
            b = int(m[3] or m[2])
            step = 1 if b >= a else -1
            for i in range(a, b + step, step):
                yield f"{m[1]}[{i}]"
        else:
            yield t


def trace():
    regs = registers(core)
    qnames = {q.replace(" ", ""): cell for cell, q in regs.items()}
    wires = {}
    for line in (F / core / "mapped.v").open():
        if not line.startswith("  assign "):
            continue
        lhs, rhs = line.split(" = ", 1)
        if not any(k in lhs for k in ["work_q[", "decision_unused[", "flat_result[", "bp_state["]):
            continue
        l = list(bits(lhs.strip()[7:]))
        r = list(bits(rhs))
        assert len(l) == len(r), (len(l), len(r), lhs[:55])
        wires.update(zip(l, r))
    roots = collections.Counter()
    unique = set()
    examples = []
    unknown = collections.Counter()
    names = {}
    for i in range(31872):
        k = f"work_q[{i}]"
        v = k
        for _ in range(10):
            if v not in wires:
                break
            v = wires[v]
        if v in qnames:
            roots["direct_Q" if k == v else "aliased_Q"] += 1
            unique.add(qnames[v])
            names.setdefault(qnames[v], []).append(i)
        elif v in ("x", "0", "1", "z"):
            roots[v] += 1
        else:
            unknown[v.split("[")[0]] += 1
            roots["other"] += 1
            examples.append([k, v])
    print(
        "work_q endpoints",
        roots,
        "unique registers",
        len(unique),
        "other",
        unknown.most_common(6),
        examples[:2],
    )
    write(
        F / core / "work_q.json",
        dict(
            width=31872,
            counts=roots,
            unique_q=len(unique),
            total_dff=len(regs),
            unresolved=unknown,
            example=examples[:3],
            independent_Q_by_signal=collections.Counter(regs[k].split("[")[0] for k in unique),
        ),
    )
    write(F / core / "work_q_map.json", names)


if __name__ == "__main__":
    trace()
