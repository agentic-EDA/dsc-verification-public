"""Verify project C bytes and identify notices, without publishing or executing the input."""
import argparse
from collections import Counter
import hashlib
import io
import json
from pathlib import Path
import zipfile

from source_tree import DSC_REVISION, MANIFEST, require_sources

# The digest identifies the exact inner archive examined, not all DSC 1.2b releases.
ARCHIVE = "DSC_model_20210623.zip"
VERSION_SHA = "bfcdd1de3887170a57071cdf54c9d127c3cffc6d2edd37403ead980e49f5e8b9"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def reference_files(path):
    """Accept the original model ZIP or the local 1.2b wrapper. Never extract files."""
    if path.stat().st_size > 128 * 1024 * 1024:
        raise ValueError("Unexpected ZIP size")
    data = path.read_bytes()
    if digest(data) != VERSION_SHA:
        with zipfile.ZipFile(io.BytesIO(data)) as wrapper:
            archives = [x for x in wrapper.infolist() if Path(x.filename).name == ARCHIVE]
            if len(archives) != 1 or archives[0].file_size > 64 * 1024 * 1024:
                raise ValueError("Expected a single DSC_model_20210623.zip")
            data = wrapper.read(archives[0])
    if digest(data) != VERSION_SHA:
        raise ValueError("This is not the specific V1.63 archive used in this review")
    with zipfile.ZipFile(io.BytesIO(data)) as original:
        return {digest(original.read(f)): f.filename for f in original.infolist()
                if not f.is_dir() and '/source/' in f.filename}


def notice(raw):
    # Classify wording only. No label represents a redistribution decision.
    if b"Broadcom" not in raw:
        return "no_broadcom_marker"
    if b"Redistribution and use in source and binary forms" in raw:
        return "broadcom_three_conditions"
    if b"VESA is hereby granted" in raw:
        if b"Field-scoped derivative of frozen VESA C model V1.63" in raw:
            return "broadcom_vesa_derivative"
        return "broadcom_contribution_to_vesa"
    raise ValueError("Unrecognized Broadcom notice")


def verify(root, archive=None):
    require_sources(root, ("model",))
    sources = json.loads(MANIFEST.read_text())["files_sha256"]
    originals = reference_files(archive) if archive else {}
    entries = []
    for name, sha in sorted(sources.items()):
        if not name.startswith("model/"):
            continue
        raw = (root / name).read_bytes()
        if digest(raw) != sha:
            raise ValueError(f"Input changed: {name}")
        row = {"path": name, "sha256": sha, "notice": notice(raw)}
        if archive:
            row["identical_vesa_source"] = originals.get(sha)
        entries.append(row)
    if len(entries) != 80:
        raise ValueError("Expected 80 files in the frozen project C manifest")
    result = {"revision": DSC_REVISION, "files_verified": len(entries),
              "notices": dict(Counter(x["notice"] for x in entries))}
    if archive:
        result["model_zip_sha256"] = VERSION_SHA
        result["exact_matches"] = sum(bool(x["identical_vesa_source"]) for x in entries)
    return {**result, "files": entries}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="DSC source directory containing model/")
    parser.add_argument("--vesa-zip", type=Path, help="optional local V1.63 archive")
    args = parser.parse_args()
    print(json.dumps(verify(args.root, args.vesa_zip), indent=2))
