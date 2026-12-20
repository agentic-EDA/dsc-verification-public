"""PPS/payload decoding and signal-by-signal trace comparators."""
from collections import Counter
from itertools import zip_longest


def decode_c(raw):
    if len(raw) < 132 or raw[:4] != b"DSCF":
        raise ValueError("invalid project C file")
    pps, data = raw[4:132], raw[132:]
    h, w = int.from_bytes(pps[6:8], "big"), int.from_bytes(pps[8:10], "big")
    slice_w = int.from_bytes(pps[12:14], "big")
    if not slice_w or w % slice_w:
        raise ValueError("unsupported slice layout")
    total = h * (w // slice_w)
    if not pps[4] & 4:
        chunk = int.from_bytes(pps[14:16], "big")
        if len(data) != total * chunk:
            raise ValueError("unexpected CBR size")
        return pps, data, [chunk] * total
    offset = 0
    chunks = []
    for _ in range(total):
        if offset + 2 > len(data):
            raise ValueError("missing C-model VBR length")
        count = int.from_bytes(data[offset:offset+2], "big")
        offset += 2
        if offset + count > len(data):
            raise ValueError("truncated C-model VBR chunk")
        chunks.append(data[offset:offset+count])
        offset += count
    if offset != len(data):
        raise ValueError("extra bytes in C-model VBR payload")
    return pps, b"".join(chunks), list(map(len, chunks))


def differences(actual, expected):
    first = None
    count = 0
    for i, (a, b) in enumerate(zip_longest(actual, expected)):
        if a != b:
            if first is None:
                first = {"index": i, "candidate": a, "expected": b}
            count += 1
    return {"compared": max(len(actual), len(expected)), "differences": count, "first": first}


BASE_FIELDS = "cycle cfg_valid pps_ready start_valid pixel_valid pixel out_ready chunk_ready cfg_ready start_ready pixel_ready pps_valid pps_data out_valid keep data chunk_valid chunk_bytes done error error_code".split()
TRACE_FIELDS = BASE_FIELDS + [
    f"core{core}_{field}" for core in (0, 1)
    for field in "valid x y c0 c1 c2 c3 peak".split()
]
SLICE_FIELDS = ("cycle core phase group_base row sample_index group_count primary_qp previous_qp fullness "
                "coded_bits chunk_count staged_qp ich_selected error_occurred cfg_ready start_ready "
                "pixel_ready done out_valid out_data chunk_valid chunk_bytes mux_bytes error_code").split()


def compare_trace(chrono, rtl):
    checked = Counter()
    failures = Counter()
    first = {}
    with chrono.open() as a, rtl.open() as b:
        for n, (left, right) in enumerate(zip_longest(a, b)):
            if left is None or right is None:
                failures["trace_length"] += 1
                first.setdefault("trace_length", {"cycle": n, "chrono_present": left is not None,
                                                  "rtl_present": right is not None})
                continue
            actual = dict(zip(TRACE_FIELDS, map(int, left.split()), strict=True))
            expected = dict(zip(TRACE_FIELDS, map(int, right.split()), strict=True))
            fields = [name for name in BASE_FIELDS if name not in
                      {"pps_data", "keep", "data", "chunk_bytes", "pixel"}]
            if expected["pixel_valid"] or actual["pixel_valid"]:
                fields.append("pixel")
            if expected["pps_valid"] or actual["pps_valid"]:
                fields.append("pps_data")
            if expected["out_valid"] or actual["out_valid"]:
                fields.extend(("keep", "data"))
                mask = sum(0xff << (8*i) for i in range(4) if expected["keep"] & (1 << i))
                actual["data"] &= mask
                expected["data"] &= mask
            if expected["chunk_valid"] or actual["chunk_valid"]:
                fields.append("chunk_bytes")
            for core in (0, 1):
                for field in ("valid", "peak"):
                    fields.append(f"core{core}_{field}")
                if actual[f"core{core}_valid"] or expected[f"core{core}_valid"]:
                    fields.extend(f"core{core}_{field}" for field in ("x", "y", "c0", "c1", "c2", "c3"))
            for name in fields:
                checked[name] += 1
                if actual[name] != expected[name]:
                    failures[name] += 1
                    first.setdefault(name, {"cycle": n, "chrono": actual[name], "rtl": expected[name]})
    return {"counts": dict(checked), "differences": dict(failures), "first": first,
            "total_checked": sum(checked.values()), "passed": bool(checked) and not failures}


def compare_slices(chrono, rtl):
    checked = Counter()
    failures = Counter()
    first = {}
    with chrono.open() as a, rtl.open() as b:
        for n, (left, right) in enumerate(zip_longest(a, b)):
            if left is None or right is None:
                failures["trace_length"] += 1
                first.setdefault("trace_length", {"row": n, "chrono_present": left is not None,
                                                  "rtl_present": right is not None})
                continue
            actual = list(map(int, left.split()))
            expected = list(map(int, right.split()))
            for name, at, want in zip(SLICE_FIELDS, actual, expected, strict=True):
                if name == "out_data" and not (actual[19] or expected[19]):
                    continue
                if name == "chunk_bytes" and not (actual[21] or expected[21]):
                    continue
                checked[name] += 1
                if at != want:
                    failures[name] += 1
                    first.setdefault(name, {"cycle": n // 2, "core": n % 2, "chrono": at, "rtl": want})
    return {"counts": dict(checked), "differences": dict(failures), "first": first,
            "total_checked": sum(checked.values()), "passed": bool(checked) and not failures}
