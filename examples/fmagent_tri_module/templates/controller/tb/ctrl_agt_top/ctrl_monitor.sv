class ctrl_monitor extends uvm_monitor;
    `uvm_component_utils(ctrl_monitor)
    virtual ctrl_if vif;
    uvm_analysis_port #(ctrl_trans) ap;
    int cycles=0, checks=0, mismatches=0, violations=0;
    int hits[4] = '{default:0};
    int old_phase=0, old_base=0, old_row=0, old_sample=0;
    covergroup ctrl_ck_cg with function sample(int ck_bin);
        option.per_instance = 1;
        ck_gate: coverpoint ck_bin {
            bins prediction_first_low = {0};
            bins prediction_first_high = {1};
            bins prediction_later_wait = {2};
            bins prediction_later_go = {3};
        }
    endgroup
    function new(string name, uvm_component parent=null);
        super.new(name,parent); ap=new("ap",this); ctrl_ck_cg=new();
    endfunction
    function void build_phase(uvm_phase phase);
        super.build_phase(phase);
        if (!uvm_config_db#(virtual ctrl_if)::get(this,"","ctrl_vif",vif))
            `uvm_fatal("CFG", "ctrl_vif missing")
    endfunction
    task run_phase(uvm_phase phase);
        int ep, eb, er, es, ck, expected_phase, expected_sample;
        bit ck_ok;
        ctrl_trans t;
        model_reset();
        forever begin
            @(posedge vif.clk);
            #1ns;
            if (!vif.driven) continue;
            model_step(int'(vif.rst_n),int'(vif.start),int'(vif.line_full),
                int'(vif.prediction_valid),int'(vif.mux_push_ready),int'(vif.mux_drained),
                int'(vif.drain_complete),int'(vif.output_drained),int'(vif.fault),
                vif.width,vif.height,vif.native_422,vif.native_420,vif.vbr_enable,ep,eb,er,es);
            if (int'(vif.phase)!==ep || int'(vif.group_base)!==eb ||
                int'(vif.row)!==er || int'(vif.sample_index)!==es) begin
                mismatches++;
                `uvm_error("MODEL_COMPARE", $sformatf("cycle %0d actual=%0d,%0d,%0d,%0d expected=%0d,%0d,%0d,%0d",
                    cycles,vif.phase,vif.group_base,vif.row,vif.sample_index,ep,eb,er,es))
            end
            ck=-1; ck_ok=1;
            if (vif.rst_n && !vif.fault && old_phase==2) begin
                ck = old_row==0 ? (vif.prediction_valid ? 1 : 0) : (vif.prediction_valid ? 3 : 2);
                expected_phase = (old_row==0 || vif.prediction_valid) ? 4 : 2;
                expected_sample = (old_row==0 || vif.prediction_valid) ? 0 : old_sample;
                ck_ok = int'(vif.phase)===expected_phase && int'(vif.sample_index)===expected_sample;
                hits[ck]++; checks++; ctrl_ck_cg.sample(ck);
                if (!ck_ok) begin
                    violations++;
                    `uvm_error("CK_PREDICT_GATE", $sformatf("cycle=%0d bin=%0d before=%0d,%0d,%0d,%0d after=%0d,%0d expected=%0d,%0d",
                        cycles,ck,old_phase,old_base,old_row,old_sample,vif.phase,vif.sample_index,expected_phase,expected_sample))
                end
            end
            $display("TRACE {\"cycle\":%0d,\"inputs\":[%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d],\"before\":[%0d,%0d,%0d,%0d],\"actual\":[%0d,%0d,%0d,%0d],\"expected\":[%0d,%0d,%0d,%0d],\"ck\":%0d,\"ck_ok\":%0d}",
                cycles,vif.rst_n,vif.start,vif.line_full,vif.prediction_valid,vif.mux_push_ready,
                vif.mux_drained,vif.drain_complete,vif.output_drained,vif.fault,vif.width,
                vif.height,vif.native_422,vif.native_420,vif.vbr_enable,
                old_phase,old_base,old_row,old_sample,vif.phase,vif.group_base,vif.row,vif.sample_index,
                ep,eb,er,es,ck,int'(ck_ok));
            t=ctrl_trans::type_id::create("observed");
            t.rst_n=vif.rst_n; t.start=vif.start; t.line_full=vif.line_full;
            t.prediction_valid=vif.prediction_valid; t.phase=vif.phase;
            t.group_base=vif.group_base; t.row=vif.row; t.sample_index=vif.sample_index;
            ap.write(t);
            old_phase=vif.phase; old_base=vif.group_base; old_row=vif.row; old_sample=vif.sample_index;
            cycles++;
        end
    endtask
    function void check_phase(uvm_phase phase);
        super.check_phase(phase);
        if (cycles==0 || checks==0) `uvm_error("NO_CHECKS", "No real controller CK checks executed")
    endfunction
    function void report_phase(uvm_phase phase);
        super.report_phase(phase);
        $display("CK_CHECKS {\"cycles\":%0d,\"checks\":%0d,\"mismatches\":%0d,\"violations\":%0d,\"hits\":[%0d,%0d,%0d,%0d]}",
            cycles,checks,mismatches,violations,hits[0],hits[1],hits[2],hits[3]);
    endfunction
endclass
