module dsce_flatness (
    input  logic enable,
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    output dsce_types_pkg::work_t result
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;
    always_comb begin : flatness_datapath
        int kind;
        logic found, signal_enabled;
        result = request;
        found = 1'b0;
        kind = 0;
        signal_enabled = request.qp >= cfg.flatness_min_qp && request.qp <= cfg.flatness_max_qp;
        if (enable) begin
            if (signal_enabled && request.s.groupCount % 4 == 3) begin
                result.s.prevIsFlat = int'(request.s.firstFlat >= 0);
                result.s.prevFirstFlat = -1;
                for (int i = 0; i < 4; i++) begin
                    if (!found) begin
                        kind = flat_kind(cfg, request, request.x + (i+1)*3);
                        if (result.s.prevIsFlat == 0 && kind != 0) begin
                            result.s.prevFirstFlat = i;
                            result.s.prevFlatnessType = kind-1;
                            found = 1'b1;
                        end else begin
                            result.s.prevIsFlat = kind;
                        end
                    end
                end
            end else if (!signal_enabled && request.s.groupCount % 4 == 3) begin
                result.s.prevFirstFlat = -1;
            end else if (request.s.groupCount % 4 == 0) begin
                result.s.firstFlat = request.s.prevFirstFlat;
                result.s.flatnessType = request.s.prevFlatnessType;
            end
            result.s.origIsFlat = int'(result.s.firstFlat >= 0 && request.s.groupCount % 4 == result.s.firstFlat);
            if (request.x >= request.s.sliceWidth-1) begin
                result.s.origIsFlat = 1;
                result.s.flatnessType = 1;
            end
            if (result.s.origIsFlat != 0 && request.s.primaryQp < cfg.rc_range_parameters[14].range_max_qp) begin
                if (result.s.flatnessType == 0 || request.s.primaryQp < cfg.somewhat_flat_qp_thresh) begin
                    result.s.stQp = imax(request.s.stQp-cfg.somewhat_flat_qp_delta, 0);
                    result.s.prevQp = imax(request.s.prevQp-cfg.somewhat_flat_qp_delta, 0);
                end else begin
                    result.s.stQp = cfg.very_flat_qp;
                    result.s.prevQp = cfg.very_flat_qp;
                end
            end
        end
    end
endmodule
