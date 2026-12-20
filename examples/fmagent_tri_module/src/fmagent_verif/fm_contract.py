import sys
"""Parse native FG/FC/CK artifacts and bind a selected CK to a checked execution profile."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil

from .common import ROOT,CASE,INPUT,command,digest,save,verify_inputs

TAG=re.compile(r"<(FG|FC|CK)-([A-Z0-9]+(?:-[A-Z0-9]+)*)>")


def _paragraph(text):
 lines=[]
 for line in text.splitlines():
  if not line.strip() and lines:
   break
  if line.lstrip().startswith("#"):
   break
  if line.strip():
   lines.append(line.strip())
 return "\n".join(lines)


def parse_spec(text,module):
    tokens=list(TAG.finditer(text))
    if not tokens:
        raise ValueError("no native FG/FC/CK tags")
    groups={}; points={}; checkpoints={}
    fg=fc=None
    for i,match in enumerate(tokens):
        kind,name=match.groups()
        line=text.count("\n",0,match.start())+1
        next_at=tokens[i+1].start() if i+1<len(tokens) else len(text)
        body=text[match.end():next_at]
        # The next tag's Markdown bullet belongs to that next record.
        body=re.sub(r"\n[ \t]*[-*+][ \t]*$","",body)
        if kind=="FG":
            if name in groups:
                raise ValueError(f"duplicate FG: {name}")
            fg=name; fc=None
            groups[fg]={"id":fg,"tag":match.group(0),"line":line,"points":[]}
        elif kind=="FC":
            if fg is None:
                raise ValueError("orphan FC")
            fc=name; key=(fg,fc)
            if key in points:
                raise ValueError(f"duplicate FC: {key}")
            points[key]={"id":fc,"tag":match.group(0),"line":line,"context":body.strip(),"checks":[]}
            groups[fg]["points"].append(points[key])
        else:
            if fg is None or fc is None:
                raise ValueError("orphan CK")
            identifier=":".join((module,fg,fc,name))
            if identifier in checkpoints:
                raise ValueError(f"duplicate checkpoint identity: {identifier}")
            statement=_paragraph(body)
            if not statement:
                raise ValueError(f"empty checkpoint: {identifier}")
            record={"checkpoint_id":identifier,"module":module,"fg":fg,"fc":fc,"ck":name,
                "source_tags":[f"FG-{fg}",f"FC-{fc}",f"CK-{name}"],"line":line,
                "statement":statement,"statement_sha256":hashlib.sha256(statement.encode()).hexdigest(),
                "function_point_context":points[(fg,fc)]["context"]}
            checkpoints[identifier]=record
            points[(fg,fc)]["checks"].append(identifier)
    if any(not g["points"] for g in groups.values()) or any(not p["checks"] for p in points.values()):
        raise ValueError("empty FG/FC hierarchy")
    return {"module":module,"groups":list(groups.values()),"checkpoints":list(checkpoints.values())}


def validate_selected_checkpoint(checkpoint):
    # A case-specific drift guard, not a general proof of natural-language specs.
    # The stable supplied CK covers BOTH first-row and later-row quadrants. A
    # sibling CK or a broad FC paragraph cannot silently widen its leaf meaning.
    text=checkpoint["statement"].replace("`","")
    first_row=re.search(r"row\s*(?:==|=)\s*0|row[- ]zero|row\s+(?:is\s+)?zero|first\s+row",text,re.I)
    required=("prediction_valid","sample_index","PREDICT")
    if not first_row or any(word.lower() not in text.lower() for word in required) or not re.search(r"hold|retain|unchanged|remain",text,re.I):
        raise ValueError("PREDICT-GATE scope drift: its own CK statement must preserve first-row bypass, later-row gate, sample clear and wait/hold; FC prose or sibling CKs cannot replace it")


def validate_bound_contract(contract):
    binding=json.loads((CASE/"binding.json").read_text())
    if contract["checkpoint_id"]!=binding["checkpoint_id"] or contract["module"]!=binding["module"]:
        raise ValueError("checkpoint has no supported execution profile")
    for key in ("bins","precondition","sampling","state","expected","model_semantics"):
        if contract[key]!=binding[key]:
            raise ValueError(f"contract differs from reviewed execution semantics: {key}")
    if contract.get("execution_profile",binding["execution_profile"])!=binding["execution_profile"]:
        raise ValueError("unsupported execution profile")
    for key,fragment in (("rtl","rtl_fragment"),("model","model_fragment")):
        source=(INPUT/binding[key]).read_text()
        if source.count(binding[fragment])!=1:
            raise ValueError(f"bound {key} source fragment changed")
    provenance=contract.get("fm_agent")
    if provenance:
        if provenance["mode"] not in ("new_native_generation","imported_existing"):
            raise ValueError("unknown FM-Agent provenance mode")
        for item in provenance["artifacts"]:
            if digest(item["path"])!=item["sha256"]:
                raise ValueError("frozen FM-Agent artifact changed")
        if digest(CASE/"binding.json")!=provenance["binding_sha256"]:
            raise ValueError("execution mapping changed after import")
        if digest(provenance["native_run_summary"])!=provenance["native_run_summary_sha256"]:
            raise ValueError("native generation receipt changed after import")
        raw_spec=next(item for item in provenance["artifacts"] if item["path"].endswith("_spec.md"))
        catalog=parse_spec(Path(raw_spec["path"]).read_text(),contract["module"])
        selected=[r for r in catalog["checkpoints"] if r["checkpoint_id"]==contract["checkpoint_id"]]
        if len(selected)!=1 or selected[0]["statement"]!=contract["checkpoint_statement"]:
            raise ValueError("contract statement differs from frozen FM-Agent CK")
        validate_selected_checkpoint(selected[0])
        for key in ("rtl","model"):
            item=contract["mapping"][key]
            if digest(item["path"])!=item["sha256"]:
                raise ValueError("mapped source changed after import")
    return binding


def import_native(summary_path,out):
    summary_path=Path(summary_path).resolve()
    native=json.loads(summary_path.read_text())
    if native.get("passed") is not True or native.get("mode")!="new_native_generation":
        raise ValueError("unaccepted native generation")
    events=[json.loads(line) for line in Path(native["trace"]).read_text().splitlines() if line.strip()]
    calls=[e for e in events if e.get("type")=="opencode_call"]
    if not calls or any(c.get("status")!="success" or c.get("metadata",{}).get("exit_code") not in (None,0) or c.get("metadata",{}).get("error") for c in calls):
        raise ValueError("native generation trace contains a failed model call")
    if native.get("trace_sha256") and digest(native["trace"])!=native["trace_sha256"]:
        raise ValueError("native generation trace changed")
    spec,info,unit=map(Path,(native["spec"],native["info"],native["rtl"]))
    for path,key in ((spec,"spec_sha256"),(info,"info_sha256")):
        if digest(path)!=native[key]:
            raise ValueError("FM-Agent artifact changed after generation")
    # Source identity is independent of labels, text, and the history carrier HEAD.
    if unit.read_text().strip()!=(INPUT/"rtl/dsce_slice_ctrl.sv").read_text().strip():
        raise ValueError("FM-Agent spec is bound to a different RTL snapshot")
    verify_inputs()
    out=Path(out).resolve(); out.mkdir(parents=True,exist_ok=False)
    result=command([sys.executable,ROOT/"scripts/fm_validate.py",unit],out/"native-validation.log")
    validation=json.loads(result)
    if validation["ready"] is not True:
        raise ValueError("FM-Agent native Profile rejected the pair")
    catalog=parse_spec(spec.read_text(),"dsce_slice_ctrl")
    binding=json.loads((CASE/"binding.json").read_text())
    selected=[r for r in catalog["checkpoints"] if r["checkpoint_id"]==binding["checkpoint_id"]]
    if len(selected)!=1:
        raise ValueError("the supplied CK identity is missing; no automatic relabeling is allowed")
    try:
        validate_selected_checkpoint(selected[0])
    except ValueError as exc:
        save(out/"rejected-contract.json",{"accepted":False,"reason":str(exc),"checkpoint":selected[0],
             "native_summary":str(summary_path),"spec_sha256":digest(spec)})
        raise
    raw=out/"raw"; raw.mkdir()
    artifacts=[]
    for path in (spec,info,unit):
        target=raw/path.name; shutil.copyfile(path,target)
        artifacts.append({"path":str(target),"sha256":digest(target),"original_path":str(path)})
    for row in catalog["checkpoints"]:
        row["scope"]="selected" if row["checkpoint_id"]==binding["checkpoint_id"] else "not_selected"
    save(out/"ck-catalog.json",catalog)
    selected=selected[0]
    contract={key:binding[key] for key in ("execution_profile","module","function","precondition","sampling","state","bins","expected","model_semantics")}
    contract.update({"checkpoint_id":selected["checkpoint_id"],"source_tags":selected["source_tags"],
        "source_commit":json.loads((INPUT/"manifest.json").read_text())["reference_commit"],
        "checkpoint_statement":selected["statement"],"function_point_context":selected["function_point_context"],
        "reference_status":"native FM-Agent artifact parsed; execution semantics bound to the supplied verified case profile",
        "fm_agent":{"mode":native["mode"],"commit":native["fm_agent_commit"],"original_kimi_spec_available":native["original_kimi_spec_available"],
        "artifacts":artifacts,"binding_sha256":digest(CASE/"binding.json"),"spec_line":selected["line"],
        "native_run_summary":str(summary_path),"native_run_summary_sha256":digest(summary_path)},
        "mapping":{"rtl":{"path":str(INPUT/binding["rtl"]),"sha256":digest(INPUT/binding["rtl"])},
        "model":{"path":str(INPUT/binding["model"]),"sha256":digest(INPUT/binding["model"]),"function":binding["function"]},
        "semantic_authority":binding["semantic_authority"]}})
    validate_bound_contract(contract)
    save(out/"contract.json",contract)
    save(out/"receipt.json",{"passed":True,"native_profile":validation,"checkpoint_count":len(catalog["checkpoints"]),
        "selected_checkpoint":contract["checkpoint_id"],"contract_sha256":digest(out/"contract.json"),"artifacts":artifacts,
        "raw_text_is_not_a_generated_checker":True})
    return out/"contract.json"


if __name__=="__main__":
    p=argparse.ArgumentParser(); p.add_argument("--native-summary",type=Path,required=True); p.add_argument("--out",type=Path,required=True)
    args=p.parse_args(); print(import_native(args.native_summary,args.out))
