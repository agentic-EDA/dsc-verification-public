"""Reviewed executable obligations bound to native controller CK identities.

These rules are a case adapter, not a natural-language-to-checker synthesizer.
The same restricted expressions are independently evaluated on trace observations
and lowered to SV for UVM checks and native functional coverage counters.
"""
import ast
import json
from pathlib import Path
import re

from .common import INPUT,digest,save
from .fm_contract import parse_spec

HOLD="ab == b and ar == r and az == s"
NORMAL="rst == 1 and fault == 0 and "


def definitions():
    rules=[]
    def add(ck,when,expect,minimum=1,normal=True,bin_name=None):
        rules.append({"ck":ck,"bin":bin_name or ck.lower().replace("-","_"),
            "when":(NORMAL if normal else "")+when,"expect":expect,"minimum_consecutive":minimum})
    add("START-ACCEPT","p == 0 and start == 1 and b > 0 and r > 0 and s > 0","ap == 1 and ab == 0 and ar == 0 and az == 0")
    add("START-IDLE-HOLD","p == 0 and start == 0","ap == p and "+HOLD,2)
    # A reachable PREDICT subsequence exercises ignored start without confusing
    # legitimate NEXT_LINE -> LOAD progress with an illicit restart.
    add("START-IGNORED","p == 4 and start == 1","ab == b and ar == r and ((s == 2 or b+s+1 == width) and ap == 8 and az == s or (s != 2 and b+s+1 != width) and ap == 4 and az == s+1)",2)
    add("LINE-WAIT","p == 1 and full == 0","ap == 1 and "+HOLD,3)
    add("LINE-ACCEPT","p == 1 and full == 1","ap == 2 and "+HOLD)
    add("ROW-INCREMENT","p == 18 and r == 0 and b > 0 and height == 3","ap == 1 and ar == 1 and ab == 0 and az == s")
    add("LAST-LINE-END","p == 18 and r+1 == height and b > 0","ap == 20 and "+HOLD)
    add("UNCONDITIONAL-VLC","p == 8 and full+pred+push+mux+drain+output_done == 0","ap == 9 and "+HOLD)
    add("UNCONDITIONAL-COMMIT","p == 12 and push == 0 and mux == 0","ap == 14 and "+HOLD)
    add("UNCONDITIONAL-FINALIZE","p == 22 and drain == 0 and output_done == 0","ap == 23 and "+HOLD)
    add("UNCONDITIONAL-COMPLETE","p == 24 and start == 0","ap == 0 and "+HOLD)
    for row,pred,bin_name in (("r == 0",0,"prediction_first_low"),("r == 0",1,"prediction_first_high"),
                              ("r > 0",0,"prediction_later_wait"),("r > 0",1,"prediction_later_go")):
        proceed="r == 0" in row or pred==1
        expect=("ap == 4 and az == 0" if proceed else "ap == 2 and az == s")+" and ab == b and ar == r"
        add("PREDICT-GATE",f"p == 2 and {row} and pred == {pred}",expect,bin_name=bin_name)
    add("SAMPLE-INCREMENT","p == 4 and b == 0 and width == 8 and s == 1","ap == 4 and az == 2 and ab == b and ar == r")
    add("SAMPLE-LIMIT","p == 4 and s == 2 and b+3 < width","ap == 8 and "+HOLD)
    add("WIDTH-BOUNDARY","p == 4 and b == 3 and width == 5 and s == 1","ap == 8 and "+HOLD)
    add("GROUP-ADVANCE","p == 14 and b == 0 and width == 8","ap == 2 and ab == 3 and ar == r and az == s")
    add("GROUP-END","p == 14 and b == 6 and width == 8","ap == 18 and "+HOLD)
    add("GROUP-BOUNDARY","p == 14 and b == 3 and width == 6","ap == 18 and "+HOLD)
    add("VLC-WAIT","p == 9 and push == 0","ap == 9 and "+HOLD,3)
    add("VLC-ACCEPT","p == 9 and push == 1","ap == 12 and "+HOLD)
    add("FLUSH-WAIT","p == 20 and mux == 0 and vbr != 0","ap == 20 and "+HOLD,3)
    add("FLUSH-VBR-PATH","p == 20 and mux == 1 and vbr != 0","ap == 21 and "+HOLD)
    add("FLUSH-NO-VBR-PATH","p == 20 and mux == 1 and vbr == 0","ap == 22 and "+HOLD)
    add("VBR-WAIT","p == 21 and drain == 0","ap == 21 and "+HOLD,3)
    add("VBR-DONE","p == 21 and drain == 1","ap == 22 and "+HOLD)
    add("OUTPUT-WAIT","p == 23 and output_done == 0","ap == 23 and "+HOLD,3)
    add("OUTPUT-DONE","p == 23 and output_done == 1","ap == 24 and "+HOLD)
    for ck,n422,n420,ap,az in (("WIDTH-DIRECT",0,0,4,2),("WIDTH-NATIVE-422",1,0,8,1),
                               ("WIDTH-NATIVE-420",0,1,8,1),("WIDTH-BOTH-FLAGS",1,1,8,1)):
        add(ck,f"p == 4 and cfg_width == 4 and n422 == {n422} and n420 == {n420} and b == 0 and s == 1",
            f"ap == {ap} and az == {az} and ab == b and ar == r")
    add("FAULT-FROM-ACTIVE","rst == 1 and fault == 1 and p == 4 and s > 0 and pred == 1","ap == 25 and "+HOLD,normal=False)
    add("FAULT-FROM-WAIT","rst == 1 and fault == 1 and p == 1 and full == 1","ap == 25 and "+HOLD,normal=False)
    add("FAULT-STICKY","p == 25 and start == 1 and full == 1 and pred == 1 and push == 1 and mux == 1 and drain == 1 and output_done == 1","ap == 25 and "+HOLD,4)
    add("FAULT-NO-EXIT","p == 25 and start == 1 and output_done == 1","ap == 25 and "+HOLD)
    add("RESET-VALUES","rst == 0 and b > 0 and r > 0 and s > 0","ap == 0 and ab == 0 and ar == 0 and az == 0",normal=False)
    add("RESET-OVER-FAULT","rst == 0 and p == 25 and fault == 1","ap == 0 and ab == 0 and ar == 0 and az == 0",normal=False)
    return rules


ALLOWED_NAMES=set("p b r s ap ab ar az rst start full pred push mux drain output_done fault cfg_width height n422 n420 vbr width".split())


def expression(text,values=None,allowed_names=None):
    """Evaluate or emit the supported expression AST; arbitrary code is rejected."""
    def visit(node):
        if isinstance(node,ast.Expression): return visit(node.body)
        if isinstance(node,ast.Name) and node.id in (ALLOWED_NAMES if allowed_names is None else allowed_names): return values[node.id] if values is not None else {"ap":"after_phase"}.get(node.id,node.id)
        if isinstance(node,ast.Constant) and type(node.value) is int: return node.value if values is not None else str(node.value)
        if isinstance(node,ast.UnaryOp) and isinstance(node.op,ast.USub) and isinstance(node.operand,ast.Constant) and type(node.operand.value) is int:
            return -node.operand.value if values is not None else str(-node.operand.value)
        if isinstance(node,ast.BoolOp):
            parts=[visit(n) for n in node.values]
            if values is not None: return all(parts) if isinstance(node.op,ast.And) else any(parts)
            return "("+(" && " if isinstance(node.op,ast.And) else " || ").join(parts)+")"
        if isinstance(node,ast.BinOp) and isinstance(node.op,(ast.Add,ast.Sub)):
            a,b=visit(node.left),visit(node.right)
            if values is not None: return a+b if isinstance(node.op,ast.Add) else a-b
            return f"({a}{'+' if isinstance(node.op,ast.Add) else '-'}{b})"
        if isinstance(node,ast.Compare) and len(node.ops)==1:
            op=node.ops[0]; a,b=visit(node.left),visit(node.comparators[0])
            ops={ast.Eq:("==",lambda:a==b),ast.NotEq:("!=",lambda:a!=b),ast.Lt:("<",lambda:a<b),
                 ast.Gt:(">",lambda:a>b),ast.LtE:("<=",lambda:a<=b),ast.GtE:(">=",lambda:a>=b)}
            if type(op) in ops:
                symbol,fn=ops[type(op)]; return fn() if values is not None else f"({a}{symbol}{b})"
        raise ValueError(f"unsupported checker expression: {text}")
    return visit(ast.parse(text,mode="eval"))


def bind(spec_path,out):
    catalog=parse_spec(Path(spec_path).read_text(),"dsce_slice_ctrl")
    selected=[]; rules=definitions()
    for rule in rules:
        matches=[c for c in catalog["checkpoints"] if c["ck"]==rule["ck"]]
        if len(matches)!=1: raise ValueError(f"missing or ambiguous raw CK: {rule['ck']}")
        rule["checkpoint_id"]=matches[0]["checkpoint_id"]
        expression(rule["when"]); expression(rule["expect"])
    selected_ids={r["checkpoint_id"] for r in rules}
    for ck in catalog["checkpoints"]:
        ck["scope"]="selected" if ck["checkpoint_id"] in selected_ids else "not_selected"
        if ck["scope"]=="selected": selected.append(ck)
        else:
            ck["reason"]=("requires internal state force; public-input-only regression" if ck["ck"]=="FAULT-DEFAULT" else
                "requires between-edge reset observation" if ck["ck"]=="RESET-SYNCHRONOUS" else
                "requires additional cfg-field/metamorphic interface" if ck["ck"] in ("SIMPLE-422-IGNORED","OTHER-FIELDS-IGNORED") else
                "API-level multi-sequence obligation; not counted as a DUT behavior CK")
    contract={"profile":"controller_multick_v1","module":"dsce_slice_ctrl","rules":rules,
        "checkpoints":selected,"catalog":catalog,"raw_spec":str(Path(spec_path).resolve()),"raw_spec_sha256":digest(spec_path),
        "inputs":{"rtl":digest(INPUT/"rtl/dsce_slice_ctrl.sv"),"model":digest(INPUT/"models/controller/module.c")},
        "sampling":"drive at falling edge; observe settled outputs +1ns after rising edge",
        "authority":"reviewed case adapter; native prose retained, not automatically synthesized checker semantics"}
    save(out,contract); return contract


def context(pins,before,after):
    names="rst start full pred push mux drain output_done fault cfg_width height n422 n420 vbr".split()
    result=dict(zip(names,pins,strict=True))
    result.update(zip(("p","b","r","s"),before,strict=True))
    result.update(zip(("ap","ab","ar","az"),after,strict=True))
    result["width"]=result["cfg_width"] >> int(bool(result["n422"] or result["n420"]))
    return result


def grade(trace,contract):
    rules=contract["rules"]; hits={r["bin"]:0 for r in rules}; streak=[0]*len(rules)
    failures=[]; mismatches=[]; observations=[]
    prior_actual=[0,0,0,0]
    for index,item in enumerate(trace):
        actual,model,pins=item["actual"],item["expected"],item["inputs"]
        if item["before"]!=prior_actual: raise ValueError("trace before-state does not follow the preceding edge")
        if actual!=model: mismatches.append({"cycle":index,"actual":actual,"model":model})
        env=context(pins,prior_actual,actual)
        for i,rule in enumerate(rules):
            enabled=bool(expression(rule["when"],env))
            streak[i]=streak[i]+1 if enabled else 0
            if enabled:
                ok=bool(expression(rule["expect"],env))
                covered=streak[i]>=rule["minimum_consecutive"]
                if covered: hits[rule["bin"]]+=1
                receipt={"cycle":index,"checkpoint_id":rule["checkpoint_id"],"bin":rule["bin"],"passed":ok,"coverage_sampled":covered}
                observations.append(receipt)
                if not ok: failures.append(receipt)
        prior_actual=actual
    covered={c["checkpoint_id"]:all(hits[r["bin"]]>0 for r in rules if r["checkpoint_id"]==c["checkpoint_id"]) for c in contract["checkpoints"]}
    return {"passed":bool(trace) and not failures and not mismatches,"cycles":len(trace),"hits":hits,
        "covered_checkpoints":covered,"covered_bins":sum(v>0 for v in hits.values()),"total_bins":len(hits),
        "functional_pct":100*sum(v>0 for v in hits.values())/len(hits),
        "failures":failures,"mismatches":mismatches,"observations":observations}


def monitor(base,contract):
    """Lower reviewed obligations into the existing UVM model-comparison monitor."""
    rules=contract["rules"]; count=len(rules)
    text=Path(base).read_text()
    text=text.replace("int hits[4] = '{default:0};",f"int hits[{count}] = '{{default:0}};\n    int streak[{count}] = '{{default:0}};")
    bins="\n".join(f'            bins {r["bin"]} = {{{i}}};' for i,r in enumerate(rules))
    cg="covergroup ctrl_ck_cg with function sample(int ck_bin);\n        option.per_instance = 1;\n        ck_multi: coverpoint ck_bin {\n"+bins+"\n        }\n    endgroup"
    text=re.sub(r"covergroup ctrl_ck_cg.*?endgroup",lambda _:cg,text,flags=re.S)
    declarations="int p,b,r,s,after_phase,ab,ar,az,rst,start,full,pred,push,mux,drain,output_done,fault,cfg_width,height,n422,n420,vbr,width;"
    text=text.replace("bit ck_ok;","bit ck_ok;\n        "+declarations)
    assigns="""ck=-1; ck_ok=1;
            p=old_phase; b=old_base; r=old_row; s=old_sample;
            after_phase=int'(vif.phase); ab=int'(vif.group_base); ar=int'(vif.row); az=int'(vif.sample_index);
            rst=int'(vif.rst_n); start=int'(vif.start); full=int'(vif.line_full); pred=int'(vif.prediction_valid);
            push=int'(vif.mux_push_ready); mux=int'(vif.mux_drained); drain=int'(vif.drain_complete);
            output_done=int'(vif.output_drained); fault=int'(vif.fault);
            cfg_width=vif.width; height=vif.height; n422=vif.native_422; n420=vif.native_420; vbr=vif.vbr_enable;
            width=cfg_width >> ((n422!=0 || n420!=0) ? 1 : 0);
"""
    for i,rule in enumerate(rules):
        assigns+=f'''            if ({expression(rule["when"])}) begin
                streak[{i}]++;
                if (streak[{i}] >= {rule["minimum_consecutive"]}) begin
                    hits[{i}]++; ctrl_ck_cg.sample({i}); ck={i};
                end
                checks++;
                if (!({expression(rule["expect"])})) begin
                    violations++; ck_ok=0;
                    `uvm_error("CK_MULTI_{rule['ck'].replace('-','_')}", $sformatf("cycle=%0d checkpoint={rule['checkpoint_id']}",cycles))
                end
            end else streak[{i}]=0;
'''
    begin=text.index("            ck=-1; ck_ok=1;")
    end=text.index('            $display("TRACE ',begin)
    text=text[:begin]+"            "+assigns+text[end:]
    begin=text.index('        $display("CK_CHECKS ')
    end=text.index("\n    endfunction",begin)
    receipt='''        for (int i=0;i<NUM_RULES;i++)
            $display("CK_RESULT {\\"index\\":%0d,\\"hits\\":%0d}",i,hits[i]);
        $display("MULTI_CK_SUMMARY {\\"cycles\\":%0d,\\"checks\\":%0d,\\"mismatches\\":%0d,\\"violations\\":%0d}",cycles,checks,mismatches,violations);'''.replace("NUM_RULES",str(count))
    return text[:begin]+receipt+text[end:]
