"""Normal bank read/write stimuli and per-edge observations for DSC storage."""

from collections import Counter, defaultdict
from pathlib import Path
from random import Random
import subprocess

from dsc_rewrite_regression import read, sha, write
from dsc_trace_ck import adjacent, compile_checks, monitor


BAND_IN = ("rst_n clear in_valid release_valid release_bank width frame_height band_height input_data "
           "read_valid0 read_valid1 read_bank0 read_bank1 address0 address1").split()
BAND_OUT = "cycle in_ready full0 full1 band_index0 band_index1 band_y0 band_y1 read_data0 read_data1".split()
PIXEL_IN = "rst_n clear release_valid in_valid width frame_height read_base p0 p1 p2 p3".split()
PIXEL_OUT = "cycle in_ready line_full line_index first0 last0 first1 last1 first2 last2 first3 last3".split()
FIELDS = {}
for domain, inputs, outputs in (("band", BAND_IN, BAND_OUT), ("pixel", PIXEL_IN, PIXEL_OUT)):
    current = {*inputs, *outputs, "release_after_full"}
    if domain == "band":
        current.add("software_oracle_agrees")
        current |= {f"oracle_{name}" for name in BAND_OUT[1:]}
        current |= {"oracle_accepted_beats", "oracle_write_bank", "oracle_accept",
                    "oracle_released_after_fill0", "oracle_released_after_fill1", "accepted"}
    else:
        current.add("paired_software_score_agrees")
        current |= {"window_all_zero", "oracle_window_matches", "oracle_written_rows", "oracle_pending_columns",
                    *(f"oracle_{name}" for name in PIXEL_OUT[1:])}
    FIELDS[domain] = current | {"prev_" + name for name in current}



def pixel_expected(drives):
    rows, pending = [], []
    written = released = 0
    for rst, clear, release, valid, width, height, base, *samples in drives:
        ready = written < height and len(rows) < 2
        active = rows[0] if rows else None
        window = [active[min(base+i,width-1)][channel] if active and base+i >= 0 else 0
                  for channel in range(4) for i in range(32)]
        values = [int(ready), int(bool(rows)), released, *(window[c*32+pos] for c in range(4) for pos in (0,31))]
        yield {"window":window,"ports":values,"rows":written,"columns":len(pending)}
        if not rst or clear:
            rows, pending = [], []
            written = released = 0
            continue
        if release and rows:
            rows.pop(0)
            released += 1
        if valid and ready:
            pending.append(samples)
            if len(pending) == width:
                rows.append(pending)
                pending = []
                written += 1


def observe(runs, directory, plans, *, report=None):
    counters, witnesses = defaultdict(Counter), defaultdict(dict)
    bindings = [(ident, name, domain, trigger, expect)
                for ident, checks in plans.items()
                for name, domain, trigger, expect in compile_checks(checks, FIELDS)]
    for run in runs:
        kind = run["kind"]
        for filename, digest in run["files_sha256"].items():
            if sha(directory / run["id"] / filename.split("/")[-1]) != digest:
                raise ValueError("Captured storage evidence changed.")
        base = directory / run["id"]
        drives = [tuple(map(int, s.split())) for s in (base/"requests.tsv").read_text().splitlines()]
        oracle = read(base/"oracle.json")
        independent = None
        if kind == "pixel":
            path = base/"pixel-expected.json"
            independent = read(path) if path.is_file() else list(pixel_expected(drives))
        checks = [(ident, name, trigger, expect) for ident,name,domain,trigger,expect in bindings if domain == kind]
        for engine in ("chronon", "rtl"):
            observed = []
            accepted_beats = 0
            released_after_fill = [0, 0]
            filename = run.get("chronon_trace","chronon.tsv") if engine == "chronon" else "rtl.tsv"
            trace = [tuple(map(int,s.split())) for s in (base/filename).read_text().splitlines()]
            for tick,(request,sample) in enumerate(zip(drives,trace,strict=True)):
                if tick != sample[0]:
                    raise ValueError("Storage input and output samples are misaligned.")
                okay, expected = oracle[str(tick)]
                if kind == "band":
                    inputs = dict(zip(BAND_IN,request,strict=True))
                    row = {**inputs, **dict(zip(BAND_OUT,sample,strict=True)),
                           **{"oracle_"+k:v for k,v in zip(BAND_OUT[1:],expected[1:],strict=True)}}
                    row["oracle_accepted_beats"] = accepted_beats
                    beats_per_band = row["width"] * row["band_height"]
                    write_bank = (accepted_beats // beats_per_band) % 2
                    row["oracle_write_bank"] = write_bank
                    live_valid = inputs["rst_n"] and not inputs["clear"] and inputs["in_valid"]
                    row["oracle_accept"] = int(live_valid and row["oracle_in_ready"])
                    row["oracle_released_after_fill0"], row["oracle_released_after_fill1"] = released_after_fill
                    row["accepted"] = int(live_valid and row["in_ready"])
                    if not inputs["rst_n"] or inputs["clear"]:
                        accepted_beats = 0
                        released_after_fill = [0, 0]
                    else:
                        bank = inputs["release_bank"]
                        if inputs["release_valid"] and row[f"oracle_full{bank}"]:
                            released_after_fill[bank] = 1
                        if row["oracle_accept"]:
                            accepted_beats += 1
                            if accepted_beats % beats_per_band == 0:
                                released_after_fill[write_bank] = 0
                    release_full = inputs["release_valid"] and row[f'full{inputs["release_bank"]}']
                    row["software_oracle_agrees"] = int(list(sample) == expected)
                else:
                    inputs = dict(zip(PIXEL_IN,request,strict=True))
                    vals = list(sample[4:132])
                    edges = [vals[c*32+e] for c in range(4) for e in (0,31)]
                    out = [*sample[:4],*edges]
                    row = {**inputs, **dict(zip(PIXEL_OUT,out,strict=True))}
                    release_full = inputs["release_valid"] and row["line_full"]
                    row["paired_software_score_agrees"] = int(okay)
                    truth = independent[tick]
                    row.update({"window_all_zero":int(not any(vals)), "oracle_window_matches":int(vals==truth["window"]),
                                "oracle_written_rows":truth["rows"],"oracle_pending_columns":truth["columns"],
                                **{"oracle_"+name:value for name,value in zip(PIXEL_OUT[1:],truth["ports"],strict=True)}})
                row["release_after_full"] = int(release_full)
                observed.append(row)
            monitor(adjacent(observed,None), checks, run["id"], engine, counters, witnesses)
    measured = defaultdict(list)
    for ident,name,domain,*_ in bindings:
        for engine in ("chronon","rtl"):
            key=(ident,name,engine)
            measured[ident].append({"check":name,"engine":engine,"domain":domain,"hits":counters[key]["hits"],
                                    "failures":counters[key]["failures"],"witnesses":witnesses[key]})
    result={"matched_frames":[],"findings":dict(measured),"runs":len(runs),
            "observed_storage_samples":sum(r["samples"] for r in runs)}
    write(report or directory/"checkpoint-measurements.json", result)
    return result
