import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
CASE = ROOT / "cases/dsc/dsce_slice_ctrl/group_init"
INPUT = ROOT / "inputs/dsc"
import shutil
VERILATOR = Path(os.environ.get("VERILATOR", shutil.which("verilator") or "verilator"))


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def command(argv, log, *, cwd=ROOT, stdin=None, env=None, timeout=600):
    log = Path(log)
    log.parent.mkdir(parents=True, exist_ok=True)
    save(log.with_suffix(".command.json"), {"argv": list(map(str, argv)), "cwd": str(cwd), "timeout": timeout})
    start = time.monotonic()
    with log.open("w") as out:
        p = subprocess.Popen(list(map(str, argv)), cwd=cwd, env=env, stdin=subprocess.PIPE if stdin is not None else subprocess.DEVNULL,
                             stdout=out, stderr=subprocess.STDOUT, start_new_session=True, text=True)
        try:
            p.communicate(stdin, timeout=timeout)
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, signal.SIGTERM)
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(p.pid, signal.SIGKILL)
                p.wait(timeout=5)
            save(log.with_suffix(".receipt.json"), {"exit_code": p.returncode, "timeout": True,
                 "seconds": time.monotonic()-start})
            raise TimeoutError(f"process timed out: {log}")
    save(log.with_suffix(".receipt.json"), {"exit_code": p.returncode, "timeout": False,
         "seconds": time.monotonic()-start})
    if p.returncode:
        raise RuntimeError(f"exit {p.returncode}: {log}")
    return log.read_text(errors="replace")


def verify_inputs():
    # Check the tracked lock, not only manifests created at import time.
    records = json.loads((ROOT / "cases/source-inputs.json").read_text())
    for row in records:
        if digest(ROOT / row["target"]) != row["sha256"]:
            raise ValueError(f"changed pinned input: {row['target']}")
    return json.loads((INPUT / "manifest.json").read_text())


def verify_sources():
    lock=json.loads((ROOT/"source-lock.json").read_text())
    actual={}
    for name in ("gen_tb","haven","rtl_coverage_agents","xverif","fm_agent"):
        if name not in lock:
            continue
        entry=lock[name]
        path=ROOT/entry["path"]
        sha=subprocess.run(["git","-C",str(path),"rev-parse","HEAD"],capture_output=True,text=True,check=True).stdout.strip()
        dirty=subprocess.run(["git","-C",str(path),"status","--porcelain","--untracked-files=no"],capture_output=True,text=True,check=True).stdout.strip()
        if sha!=entry["commit"] or dirty:
            raise ValueError(f"dependency differs from source lock: {name}")
        actual[name]={"commit":sha,"tracked_changes":False}
    return actual
