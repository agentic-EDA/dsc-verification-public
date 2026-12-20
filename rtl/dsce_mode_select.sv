module dsce_mode_select (
    input  logic enable,
    input  logic decide_enable,
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    output dsce_types_pkg::work_t result,
    output logic ich_preferred
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;
    always_comb begin : reconstruction_commit
        int c;
        work_t decision;
        result = request;
        decision = request;
        decision.s.prevIchSelected = request.s.ichSelected;
        ich_preferred = 1'b0;
        c = 0;
        if (decide_enable) begin
            ich_preferred = choose_ich(cfg, decision, adjusted_size(cfg, request.s, 0),
                                      sx(request.s.cpntBitDepth[0])+1-qlevel(cfg, request.s, request.s.primaryQp, 0));
        end
        if (enable) begin
            for (int i = 0; i < 3; i++) begin
                for (int u = 0; u < 4; u++) begin
                    if (u < request.s.unitsPerGroup) begin
                        c = sx(request.s.unitCType[u]);
                        if (request.s.midpointSelected[u] != 0 && i <= request.valid_samples) result.m.curr[c][16+i] = request.s.midpointRecon[u][i];
                    end
                end
                if (request.s.ichSelected != 0) begin
                    for (int k = 0; k < 4; k++) begin
                        if (k < request.s.numComponents) result.m.curr[k][16+i] = request.s.ichPixels[i][k];
                    end
                end
            end
            for (int k = 0; k < 4; k++) begin
                if (k < request.s.numComponents) result.s.leftRecon[k] = result.m.curr[k][16+request.valid_samples-1];
            end
        end
    end
endmodule
