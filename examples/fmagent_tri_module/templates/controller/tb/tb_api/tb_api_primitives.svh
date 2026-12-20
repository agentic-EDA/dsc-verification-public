function automatic void _require_vif();
    if (vif == null) `uvm_fatal("TB_API", "ctrl vif not configured")
endfunction
task automatic cycle(input int rst=1, input int start=0, input int full=0,
    input int pred=0, input int push=0, input int mux=0, input int drain=0,
    input int output_done=0, input int fault=0, input int width=9,
    input int height=2, input int n422=0, input int n420=0, input int vbr=0);
    _require_vif();
    @(negedge vif.clk);
    vif.rst_n = rst != 0; vif.start = start != 0;
    vif.line_full = full != 0; vif.prediction_valid = pred != 0;
    vif.mux_push_ready = push != 0; vif.mux_drained = mux != 0;
    vif.drain_complete = drain != 0; vif.output_drained = output_done != 0;
    vif.fault = fault != 0; vif.width = width; vif.height = height;
    vif.native_422 = n422; vif.native_420 = n420; vif.vbr_enable = vbr;
    vif.driven = 1;
    @(posedge vif.clk);
    #2ns; // Monitor samples settled outputs at +1ns, before item_done.
endtask
task automatic write(input logic [DATA_W-1:0] data);
    _require_vif();
    cycle(vif.rst_n,vif.start,vif.line_full,data,vif.mux_push_ready,
          vif.mux_drained,vif.drain_complete,vif.output_drained,vif.fault,
          vif.width,vif.height,vif.native_422,vif.native_420,vif.vbr_enable);
endtask
task automatic read(output logic [DATA_W-1:0] data);
    _require_vif(); data = vif.prediction_valid;
endtask
