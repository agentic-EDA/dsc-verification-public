"""Replay previously recorded measurements using the original scoring functions."""
import json
from collections import Counter
from hashlib import file_digest


def read(path):
    return json.loads(path.read_text())


def write(path, value):
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n")
    temporary.replace(path)


def sha(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def measure(rules, requested):
    hits, violations, missing, observed = 0, 0, [], {}
    for name, bins in requested.items():
        for key in bins:
            entry = rules.get(name, {}).get(key)
            label = f"{name}/{key}"
            if entry and entry["hits"]:
                hits += entry["hits"]
                violations += entry["violations"]
                observed[label] = entry
            else:
                missing.append(label)
    status = "FAIL" if violations else "NOT_TRIGGERED" if not hits else "PARTIAL_HIT" if missing else "PASS"
    return {"status": status, "hits": hits, "violations": violations, "required_bins": len(observed) + len(missing),
            "hit_bins": len(observed), "missing": missing, "observed": observed}


def count(rows):
    states = Counter(r["status"] for r in rows)
    return {"registered": len(rows), "triggered": sum(bool(r["hits"]) for r in rows),
            "pass": states["PASS"], "partial_hit": states["PARTIAL_HIT"], "fail": states["FAIL"],
            "not_triggered": states["NOT_TRIGGERED"], "blocked": states["BLOCKED"]}


def condition_coverage(bindings, reports):
    unique_bins = {(panel, rule, b) for panel, rules in bindings.values() for rule, bins in rules.items() for b in bins}
    hits = [reports[panel]["rules"].get(rule, {}).get(b) for panel, rule, b in sorted(unique_bins) if panel in reports]
    return {"registered": len(unique_bins), "hit": sum(bool(item and item["hits"]) for item in hits),
            "clean": sum(bool(item and item["hits"] and not item["violations"]) for item in hits)}
