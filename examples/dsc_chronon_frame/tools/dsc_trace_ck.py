"""Run model-authored checks on frozen DSC frame and controller traces."""

import ast
from collections import Counter, defaultdict
import gzip
from itertools import chain, zip_longest

from dsc_check_expression import evaluate, expression
from frame_checks import SLICE_FIELDS, TRACE_FIELDS, decode_c


CONTROL_FIELDS = "cycle core start line_full prediction_valid mux_push_ready mux_drained drain_complete output_drained fault".split()
INTERNAL_FIELDS = ("frame_width slice_width pps_index frame_active half begin_band active_bank active_y "
                   "write_bank address x row band_row next_band full release_valid release_bank output_active "
                   "output_bank output_row output_column output_y chunk_pos chunk_length metadata_sent band_done "
                   "band_done_bank band_index0 band_y0 phase0 pixel_y0 read_valid0 read_bank0 read_address0 "
                   "cfg_x0 cfg_y0 recon_valid0 phase1 pixel_y1 read_valid1 read_bank1 read_address1 "
                   "cfg_x1 cfg_y1 recon_valid1").split()
FRAME_FIELDS = [*TRACE_FIELDS, "project_c_pps_at_index", "project_c_frame_height", "project_c_slice_height",
                *("internal_" + field for field in INTERNAL_FIELDS)]
SIMPLE_FIELDS = {
    "frame": FRAME_FIELDS,
    "controller": [*SLICE_FIELDS, "configured_slice_width", *("input_" + name for name in CONTROL_FIELDS[2:])],
    "project_c": [f"{topic}_{suffix}" for topic in ("pps", "payload", "chunks")
                  for suffix in ("compared", "differences")],
}
FIELDS = {
    domain: set(fields if domain == "project_c" else chain(fields, ("prev_" + f for f in fields)))
    for domain, fields in SIMPLE_FIELDS.items()
}


def adjacent(stream, key):
    prior = {}
    for row in stream:
        group = row.get(key)
        previous = prior.get(group)
        if previous is not None:
            if row["cycle"] != previous["cycle"] + 1:
                raise ValueError("Trace samples are not contiguous.")
            yield {**row, **{"prev_" + name: value for name, value in previous.items()}}
        prior[group] = row


def predicate_flags(trigger, assertion):
    """Reject checks that merely restate their own conditions or reference data."""
    def same(left, right):
        return ast.dump(left,include_attributes=False)==ast.dump(right,include_attributes=False)

    def required_terms(node):
        if isinstance(node, ast.BoolOp) and isinstance(node.op, ast.And):
            return {term for item in node.values for term in required_terms(item)}
        return {ast.dump(node, include_attributes=False)}

    issues = set()
    if same(trigger,assertion):
        issues.add("same_expression_as_trigger")
    elif required_terms(assertion) <= required_terms(trigger):
        issues.add("assertion_already_required_by_trigger")
    for node in ast.walk(assertion):
        if isinstance(node,ast.Compare) and len(node.ops)==1 and same(node.left,node.comparators[0]):
            issues.add("reflexive_comparison")
    functions = {node.func for node in ast.walk(assertion) if isinstance(node,ast.Call)}
    names = {node.id for node in ast.walk(assertion) if isinstance(node,ast.Name) and node not in functions}
    # This flag compares an actual observed window with the independently computed window.
    mixed = {"oracle_window_matches","prev_oracle_window_matches"}
    if names and all(n.startswith(("expected_","oracle_","project_c_","prev_expected_","prev_oracle_",
                                   "prev_project_c_")) and n not in mixed for n in names):
        issues.add("reference_only_expression")
    return sorted(issues)


def compile_checks(checks, fields=FIELDS):
    if not isinstance(checks, list) or not 1 <= len(checks) <= 5:
        raise ValueError("An executable proposition needs one to five checks.")
    result = []
    used = set()
    for check in checks:
        if set(check) != {"name", "domain", "when", "expect"}:
            raise ValueError("A check needs name, domain, when and expect.")
        name, domain = check["name"], check["domain"]
        if not isinstance(domain, str) or domain not in fields:
            raise ValueError(f"Unknown observation domain {domain!r}; choose one of {', '.join(fields)}.")
        if not isinstance(name, str) or not name or len(name) > 50 or name in used:
            raise ValueError("Use distinct nonempty check names of at most 50 characters.")
        used.add(name)
        trigger = expression(check["when"], fields[domain], allow_constant_trigger=True)
        assertion = expression(check["expect"], fields[domain])
        if issues := predicate_flags(trigger,assertion):
            raise ValueError(f"{name}: check the observed behavior ({', '.join(issues)}).")
        result.append((name, domain, trigger, assertion))
    return result


def monitor(stream, checks, case, engine, counters, witnesses):
    for item in stream:
        for ident, name, trigger, expect in checks:
            hit = evaluate(trigger, item)
            if type(hit) is not bool:
                raise ValueError(f"{ident}/{name} trigger needs a boolean comparison.")
            if not hit:
                continue
            key = (ident, name, engine)
            counters[key]["hits"] += 1
            success = evaluate(expect, item)
            if type(success) is not bool:
                raise ValueError(f"{ident}/{name} expectation needs a boolean comparison.")
            if not success:
                counters[key]["failures"] += 1
            event = "hit" if success else "failure"
            if event not in witnesses[key]:
                witnesses[key][event] = {"case": case, "inputs_and_outputs": item}
