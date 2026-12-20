module dsce_entropy (
    input  logic enable,
    input  logic initialize_group,
    input  logic ich_preferred,
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    output dsce_types_pkg::work_t result,
    output dsce_types_pkg::code_t code
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;

    // Pure return-value form is supported by the synthesis frontend.
    function automatic code_t append_code(input code_t stream, input int ssp,
                                           input int value, input int count);
        code_t updated;
        logic [127:0] mask;
        updated = stream;
        mask = (128'd1 << count)-1;
        updated.bits[ssp] = (stream.bits[ssp] << count) | (128'($unsigned(value)) & mask);
        updated.length[ssp] = sx(stream.length[ssp])+count;
        return updated;
    endfunction

    always_comb begin : entropy_datapath
        int u, c, ssp, qp, level, adjusted, maximum, size, prefix_value, maximum_prefix;
        int required [0:2];
        int escape_size, alternate_prefix, group_bits, fullness;
        logic disallow_ich, all_within, ich_selected, short_ich_unit;
        result = request;
        code = '0;
        u = request.unit_index;
        c = 0;
        ssp = 0;
        qp = request.s.primaryQp;
        level = 0;
        adjusted = 0;
        maximum = 0;
        size = 0;
        prefix_value = 0;
        maximum_prefix = 0;
        escape_size = 0;
        alternate_prefix = 0;
        group_bits = 0;
        fullness = request.s.bufferFullness;
        disallow_ich = 1'b0;
        all_within = 1'b1;
        ich_selected = 1'b0;
        short_ich_unit = 1'b0;
        for (int i = 0; i < 3; i++) required[i] = 0;
        if (enable && initialize_group) begin
            result.s.midpointSelected = '0;
            result.s.prevNumBits = request.s.numBits;
            result.s.forceMpp = 0;
            group_bits = (3*cfg.bits_per_pixel+15) >>> 4;
            if ((((cfg.bits_per_pixel*request.s.sliceWidth)&15) != 0 && request.s.numBitsChunk+group_bits+8 == cfg.chunk_size*8) ||
                request.s.numBitsChunk+group_bits+8 > cfg.chunk_size*8) begin
                fullness -= 8;
                if (fullness < group_bits-request.s.unitsPerGroup) result.s.forceMpp = 1;
            end else if (cfg.vbr_enable == 0 && request.s.pixelCount >= cfg.initial_xmit_delay) begin
                if (fullness < group_bits-request.s.unitsPerGroup) result.s.forceMpp = 1;
            end
        end else if (enable) begin
            c = sx(request.s.unitCType[u]);
            ssp = sx(request.s.unitSspMap[u]);
            level = qlevel(cfg, request.s, qp, c);
            adjusted = adjusted_size(cfg, request.s, u);
            disallow_ich = cfg.bits_per_component == 16 && u == 0 && 3*level <= 3-adjusted;
            if (u == 0) result.s.prevIchSelected = request.s.ichSelected;
            if (u == 0 && request.s.groupCount % 4 == 3 && qp >= cfg.flatness_min_qp && qp <= cfg.flatness_max_qp)
                begin
                    code = append_code(code, ssp, int'(request.s.prevFirstFlat >= 0), 1);
                    result.s.numBits += 1;
                end
            if (u == 0 && request.s.groupCount % 4 == 0 && request.s.firstFlat >= 0) begin
                if (qp >= cfg.somewhat_flat_qp_thresh) begin
                    code = append_code(code, ssp, request.s.flatnessType, 1);
                    result.s.numBits += 1;
                end
                else result.s.flatnessType = 0;
                begin
                    code = append_code(code, ssp, request.s.firstFlat, 2);
                    result.s.numBits += 2;
                end
            end
            short_ich_unit = u > 0 && request.s.ichSelected != 0;
            if (short_ich_unit) begin
                for (int i = 0; i < 3; i++) begin
                    if (sx(request.s.ichIndexUnitMap[i]) == u) begin
                        code = append_code(code, ssp, sx(request.s.ichLookup[i]), 5);
                        result.s.numBits += 5;
                    end
                end
            end else begin
                for (int i = 0; i < 3; i++) begin
                    required[i] = residual_size(sx(request.s.quantizedResidual[u][i]));
                    maximum = imax(maximum, required[i]);
                    if (request.s.origWithinQerr[i] == 0) all_within = 1'b0;
                end
                if (request.s.forceMpp != 0 || maximum >= sx(request.s.cpntBitDepth[c])-level) begin
                    maximum = sx(request.s.cpntBitDepth[c])-level;
                    for (int i = 0; i < 3; i++) required[i] = maximum;
                end
                size = imax(adjusted, maximum);
                prefix_value = imax(maximum-adjusted, 0);
                if (u == 0 && result.s.prevIchSelected != 0 && !disallow_ich) prefix_value++;
                result.s.ichSelected = 0;
                escape_size = sx(request.s.cpntBitDepth[0])+1-qlevel(cfg, request.s, qp, 0);
                alternate_prefix = result.s.prevIchSelected != 0 ? 0 : escape_size-adjusted;
                if (u == 0 && all_within && request.s.forceMpp == 0 && !disallow_ich)
                    ich_selected = ich_preferred;
                if (ich_selected) begin
                    result.s.ichSelected = 1;
                    if (result.s.prevIchSelected != 0) begin
                        code = append_code(code, ssp, 1, alternate_prefix+1);
                        result.s.numBits += alternate_prefix+1;
                    end
                    else begin
                        code = append_code(code, ssp, 0, alternate_prefix);
                        result.s.numBits += alternate_prefix;
                    end
                    for (int i = 0; i < 3; i++) begin
                        if (sx(request.s.ichIndexUnitMap[i]) == u) begin
                            code = append_code(code, ssp, sx(request.s.ichLookup[i]), 5);
                            result.s.numBits += 5;
                        end
                    end
                    result.s.rcSizeUnit = '0;
                    result.s.rcSizeUnit[0] = 16;
                end else begin
                    maximum_prefix = maximum_residual(cfg, request.s, c) + int'(u == 0 && !disallow_ich)-adjusted;
                    if (cfg.bits_per_component == 16 && u == 0 && level == 0 && disallow_ich && maximum_prefix+48 > 61) begin
                        maximum_prefix = 13;
                        prefix_value = 13;
                        maximum = sx(request.s.cpntBitDepth[c])-level;
                        size = maximum;
                        for (int i = 0; i < 3; i++) required[i] = maximum;
                    end
                    if (prefix_value == maximum_prefix) begin
                        code = append_code(code, ssp, 0, maximum_prefix);
                        result.s.numBits += maximum_prefix;
                    end
                    else begin
                        code = append_code(code, ssp, 1, prefix_value+1);
                        result.s.numBits += prefix_value+1;
                    end
                    for (int i = 0; i < 3; i++) begin
                        if (maximum == sx(request.s.cpntBitDepth[c])-level) begin
                            begin
                                code = append_code(code, ssp, sx(request.s.quantizedResidualMid[u][i]), size);
                                result.s.numBits += size;
                            end
                            result.s.midpointSelected[u] = 1;
                        end else begin
                            begin
                                code = append_code(code, ssp, sx(request.s.quantizedResidual[u][i]), size);
                                result.s.numBits += size;
                            end
                            result.s.midpointSelected[u] = 0;
                        end
                    end
                    result.s.rcSizeUnit[u] = maximum*3+1;
                    result.s.predictedSize[u] = (2+required[0]+required[1]+2*required[2]) >>> 2;
                end
            end
        end
    end
endmodule
