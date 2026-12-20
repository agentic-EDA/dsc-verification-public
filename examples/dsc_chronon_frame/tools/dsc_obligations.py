"""Split FM checkpoints without counting the component predicates as separate CKs."""

from collections import Counter

from frame_checks import decode_c

TAIL_PORTS = (
    "out_valid",
    "out_ready",
    "out_keep",
    "chunk_valid",
    "chunk_ready",
    "chunk_bytes",
)
MSB = {n: ((1 << n) - 1) << (4 - n) for n in range(1, 5)}


def ensure(ok, why):
    if not ok:
        raise ValueError(why)


def layers(claim):
    parts = {k for k in ("pps", "payload", "chunks") if f"[L1:{k}]" in claim}
    return parts, "[L2:trace]" in claim


def compile_members(item, source):
    """Compile the DSL only. The LLM selects the observations and stimulus."""
    needed, timing = layers(source["claim"])
    members = item["checks"]
    ensure(
        isinstance(members, list) and 2 <= len(members) <= 16,
        "all_of needs 2..16 checks",
    )
    pieces = []
    for child in members:
        kind = child["kind"]
        if kind == "project_c":
            ensure(
                set(child) == {"kind", "parts"}
                and isinstance(child["parts"], list)
                and child["parts"],
                "Invalid project_c member",
            )
            pieces.append({"oracle": child["parts"]})
        elif kind == "port":
            ensure(
                set(child) == {"kind", "when", "expect", "after"}, "Invalid port member"
            )
            pieces.append({k: child[k] for k in ("when", "expect", "after")})
        elif kind == "chunk_tail":
            ensure(
                source.get("tail_contract")
                and set(child) == {"kind", "masks", "after_end"}
                and isinstance(child["masks"], list)
                and all(type(m) is int for m in child["masks"])
                and child["masks"] == list(MSB.values())
                and type(child["after_end"]) is int
                and child["after_end"] == 0,
                "Check out_keep in order 1..4 per SPEC/dsce_frame_top.md L11 and pending metadata after the last beat",
            )
            pieces.extend(
                {"remaining": n, "mask": mask}
                for n, mask in enumerate(child["masks"], 1)
            )
            pieces.append({"pending_end": child["after_end"]})
        else:
            raise ValueError(f"Unsupported all_of member {kind}")
    validate_members(
        pieces, source["module"], source["claim"], bool(source.get("tail_contract"))
    )
    return pieces, "L1+L2" if needed and timing else ("L1" if needed else "L2")


def validate_members(pieces, module, claim, corrected):
    ensure(isinstance(pieces, list) and 2 <= len(pieces) <= 20, "Incomplete all_of")
    required, timing = layers(claim)
    parts = []
    masks = {}
    ends = 0
    for p in pieces:
        if set(p) == {"oracle"}:
            ensure(
                isinstance(p["oracle"], list) and p["oracle"], "Missing C observation"
            )
            parts.extend(p["oracle"])
        elif set(p) == {"remaining", "mask"}:
            n = p["remaining"]
            ensure(
                type(n) is int
                and n in MSB
                and n not in masks
                and type(p["mask"]) is int,
                "Invalid mask",
            )
            masks[n] = p["mask"]
        elif set(p) == {"pending_end"}:
            ensure(
                type(p["pending_end"]) is int and p["pending_end"] == 0,
                "Invalid end condition",
            )
            ends += 1
        else:
            ensure(set(p) == {"when", "expect", "after"}, "Invalid member fields")
    if masks or ends or corrected:
        ensure(
            module == "dsce_frame_output" and masks == MSB and ends == 1,
            "Incomplete chunk tail checks",
        )
    ensure(
        Counter(parts) == Counter(required),
        "Each required project C part must occur exactly once",
    )
    if timing:
        ensure(any("oracle" not in p for p in pieces), "Missing [L2:trace] observation")
    else:
        ensure(
            all("oracle" in p for p in pieces),
            "No [L2:trace] tag. Port checks need a trace requirement. "
            "If the CK also requires timing, defer it with the missing evidence. "
            "Do not remove a required observation or infer timing from the C bytes.",
        )


def expand(checks):
    for ck in checks:
        if "members" not in ck:
            yield ck
        else:
            base = {k: v for k, v in ck.items() if k != "members"}
            for i, piece in enumerate(ck["members"], 1):
                yield {**base, "id": f"{ck['id']}-S{i:02d}", **piece}


def aggregate(checks, outcomes):
    """A parent triggers only after every part has been seen. Never add cycles to frame counts."""
    result = {}
    for parent in checks:
        key = parent["id"]
        if "members" not in parent:
            result[key] = outcomes[key]
            continue
        subs = {p["id"]: outcomes[p["id"]] for p in expand([parent])}
        triggered = all(r["triggered"] > 0 for r in subs.values())
        passed = triggered and all(r["passed"] for r in subs.values())
        result[key] = {
            "module": parent["module"],
            "mode": "all_of",
            "triggered": int(triggered),
            "matched": int(passed),
            "passed": passed,
            "members": subs,
            "missing": [k for k, r in subs.items() if not r["triggered"]],
            "mismatches": [k for k, r in subs.items() if r["triggered"] > r["matched"]],
        }
        old = {}
        for child in expand([parent]):
            if "remaining" not in child:
                continue
            data = subs[child["id"]]
            n = child["remaining"]
            old[str(n)] = {
                "expected": (1 << n) - 1,
                "triggered": data["triggered"],
                "matched": sum(v["low_mask_matches"] for v in data["cases"].values()),
            }
        if old:
            result[key]["original_masks"] = old
            result[key]["original_mask_status"] = (
                "mismatch"
                if any(r["triggered"] != r["matched"] for r in old.values())
                else "unobserved"
                if not all(r["triggered"] for r in old.values())
                else "matched"
            )
    return result


def observe_tail(path, instance, reference):
    """Predict the cursor from project-C lengths and handshake counts, never from DUT keep."""
    sizes = decode_c(reference.read_bytes())[2]
    ensure(
        sizes and min(sizes) > 0,
        "Tail monitor requires positive project-C chunk lengths",
    )
    with path.open() as stream:
        fields = stream.readline().split()
        indexes = [1 + fields.index(instance + "." + port) for port in TAIL_PORTS]
        return observe_words(
            sizes,
            (
                (int(v[0]), *(int(v[i]) for i in indexes))
                for line in stream
                if (v := line.split())
            ),
        )


def observe_words(sizes, words):
    index, offset, metadata = 0, 0, False
    stats = {k: {"triggered": 0, "matched": 0} for k in (*MSB, 0)}
    # A frame may exercise only one of the four widths. The other widths
    # contribute zero to the historical comparison, not a missing record.
    for n in MSB:
        stats[n]["low_mask_matches"] = 0
    last = None

    def check(n, cycle, expected, actual):
        row = stats[n]
        row["triggered"] += 1
        row["matched"] += int(expected == actual)
        event = {"cycle": cycle, "chunk": index, "expected": expected, "actual": actual}
        row.setdefault("first_match" if actual == expected else "first_mismatch", event)
        if n:
            row["low_mask_matches"] += int(actual == (1 << n) - 1)

    for cycle, valid, ready, keep, cv, cr, size in words:
        ensure(last is None or cycle == last + 1, "Non-contiguous output samples")
        last = cycle
        if index == len(sizes):
            ensure(not valid and not cv, "Output after final chunk")
            continue
        remaining = sizes[index] - offset
        if remaining == 0:
            # Only the old chunk still owns the interface here. No bubble is required
            # if both payload and metadata completed and the next chunk can start.
            check(0, cycle, 0, valid)
        elif valid:
            if remaining <= 4:
                check(remaining, cycle, MSB[remaining], keep)
            if ready:
                offset += min(remaining, 4)
        if cv and cr:
            ensure(
                not metadata and size == sizes[index],
                f"Unexpected length handshake at {cycle}",
            )
            metadata = True
        if metadata and offset == sizes[index]:
            index += 1
            offset, metadata = 0, False
    ensure(index == len(sizes), "Missing payload or metadata at end of frame")
    return stats
