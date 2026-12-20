"""Check the DSC inputs against the archived revision by file content."""
from hashlib import sha256
import json
from pathlib import Path


DSC_REVISION = "ed696616e62c885e3df1f42d1885cfb9f033bf37"
MANIFEST = Path(__file__).resolve().parents[1] / "results/source_manifest.json"


def require_sources(path, sections=("rtl", "model")):
    data = json.loads(MANIFEST.read_text())
    if data["dsce_rtl_cmodel_revision"] != DSC_REVISION:
        raise ValueError("the source manifest does not match the DSC revision")
    files = data["files_sha256"]
    changed = []
    for name, expected in files.items():
        if name.partition("/")[0] not in sections:
            continue
        file = path / name
        if not file.is_file() or sha256(file.read_bytes()).hexdigest() != expected:
            changed.append(name)
    if changed:
        raise SystemExit(f"Source differs from the archived DSC revision: {', '.join(changed[:6])}. "
                         "Use the local DSC source tree matching results/source_manifest.json.")
