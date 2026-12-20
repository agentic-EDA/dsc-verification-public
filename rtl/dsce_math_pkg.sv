// Bounded combinational arithmetic shared by the handwritten datapaths.
package dsce_math_pkg;
    import dsce_types_pkg::*;

    function automatic state_t initial_state(input cfg_t cfg);
        state_t s;
        s = '0;
        s.isEncoder = 1;
        s.sliceWidth = cfg.slice_width >>> int'(cfg.native_420 != 0 || cfg.native_422 != 0);
        s.unitsPerGroup = cfg.native_422 != 0 ? 4 : 3;
        s.numComponents = s.unitsPerGroup;
        s.numSsps = s.unitsPerGroup;
        s.pixelsInGroup = 3;
        s.ichIndicesInGroup = 3;
        s.native420 = cfg.native_420;
        s.firstFlat = -1;
        s.prevFirstFlat = -1;
        s.rcXformOffset = cfg.initial_offset+cfg.second_line_ofs_adj;
        for (int c = 0; c < 4; c++) begin
            s.cpntBitDepth[c] = cfg.bits_per_component;
            if (cfg.convert_rgb != 0 && (c == 1 || c == 2) && cfg.bits_per_component != 16)
                s.cpntBitDepth[c] = cfg.bits_per_component+1;
            s.unitCType[c] = c;
            s.unitSspMap[c] = c;
            if (cfg.bits_per_component == 16) s.maxSeSize[c] = 64;
            else if (c == 0) s.maxSeSize[c] = cfg.bits_per_component*4+4;
            else if (c == 3) s.maxSeSize[c] = cfg.bits_per_component*4;
            else s.maxSeSize[c] = (cfg.bits_per_component+cfg.convert_rgb)*4;
            for (int j = 0; j < 32; j++) begin
                if (c < s.numComponents) s.history_pixel[c][j] = 1 << (int'(s.cpntBitDepth[c])-1);
            end
        end
        for (int i = 0; i < 6; i++) s.ichIndexUnitMap[i] = i%3;
        if (cfg.native_422 != 0) s.ichIndexUnitMap[0] = 3;
        return s;
    endfunction

    function automatic int sx(input logic [31:0] value);
        return $signed(value);
    endfunction

    function automatic int imin(input int a, input int b);
        return a < b ? a : b;
    endfunction

    function automatic int imax(input int a, input int b);
        return a > b ? a : b;
    endfunction

    function automatic int clamp(input int value, input int low, input int high);
        return value > high ? high : (value < low ? low : value);
    endfunction

    function automatic int iabs(input int value);
        return value < 0 ? -value : value;
    endfunction

    function automatic int bit_length(input int value);
        int result;
        result = 0;
        for (int i = 0; i < 31; i++) begin
            if ((value >> i) != 0) result = i + 1;
        end
        return result;
    endfunction

    function automatic int residual_size(input int value);
        if (value == 0) return 0;
        return bit_length(value < 0 ? ~value : value) + 1;
    endfunction

    localparam int L8 [0:31] = '{0,0,0,1,1,2,2,3,3,4,4,5,5,5,6,7,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    localparam int C8 [0:31] = '{0,1,2,2,3,3,4,4,5,5,6,6,7,8,8,8,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    localparam int L10[0:31] = '{0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,7,8,9,0,0,0,0,0,0,0,0,0,0,0,0};
    localparam int C10[0:31] = '{0,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,10,10,10,0,0,0,0,0,0,0,0,0,0,0,0};
    localparam int L12[0:31] = '{0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,9,10,11,0,0,0,0,0,0,0,0};
    localparam int C12[0:31] = '{0,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,12,12,12,0,0,0,0,0,0,0,0};
    localparam int L14[0:31] = '{0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,11,12,13,0,0,0,0};
    localparam int C14[0:31] = '{0,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,14,14,14,0,0,0,0};
    localparam int L16[0:31] = '{0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13,13,14,15};
    localparam int C16[0:31] = '{0,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13,14,14,15,16,16,16};

    function automatic int qlevel(input cfg_t cfg, input state_t s, input int qp, input int component);
        int level;
        logic luma;
        luma = component % 3 == 0 || (cfg.native_420 != 0 && component == 1);
        level = 0;
        if (qp >= 0 && qp < 32) begin
            case (cfg.bits_per_component)
                8:  level = luma ? L8[qp]  : C8[qp];
                10: level = luma ? L10[qp] : C10[qp];
                12: level = luma ? L12[qp] : C12[qp];
                14: level = luma ? L14[qp] : C14[qp];
                16: level = luma ? L16[qp] : C16[qp];
                default: level = 0;
            endcase
        end
        if (!luma && s.cpntBitDepth[0] == s.cpntBitDepth[1]) level = imax(0, level - 1);
        return level;
    endfunction

    function automatic int quantize(input int value, input int level);
        int offset;
        offset = level == 0 ? 0 : (1 << (level - 1)) - 1;
        return value > 0 ? (value + offset) >>> level : -((offset - value) >>> level);
    endfunction

    function automatic int line_sample(input cfg_t cfg, input int depth, input int value);
        int shift_bits, rounding;
        shift_bits = imax(depth - cfg.linebuf_depth, 0);
        rounding = shift_bits == 0 ? 0 : 1 << (shift_bits - 1);
        return imin((value + rounding) >>> shift_bits, (1 << cfg.linebuf_depth) - 1) << shift_bits;
    endfunction

    function automatic int orig_at(input work_t w, input int component, input int position);
        return sx(w.m.orig[component][clamp(position - w.base, 0, 31)]);
    endfunction

    function automatic int prev_at(input work_t w, input int component, input int position);
        return sx(w.m.prev[component][clamp(position - w.base + 16, 0, 31)]);
    endfunction

    function automatic int curr_at(input work_t w, input int component, input int position);
        return sx(w.m.curr[component][clamp(position - w.base + 16, 0, 31)]);
    endfunction

    function automatic int adjusted_size(input cfg_t cfg, input state_t s, input int unit_index);
        int c, new_level, previous_level;
        c = sx(s.unitCType[unit_index]);
        new_level = qlevel(cfg, s, s.primaryQp, c);
        previous_level = qlevel(cfg, s, s.prevPrimaryQp, c);
        return clamp(sx(s.predictedSize[unit_index]) + previous_level - new_level,
                     0, sx(s.cpntBitDepth[c]) - new_level - 1);
    endfunction

    function automatic int flat_kind(input cfg_t cfg, input work_t w, input int position);
        int q, threshold, low_value, high_value;
        logic very_flat, somewhat_flat;
        q = imax(w.s.primaryQp - cfg.somewhat_flat_qp_delta, 0);
        if (position + 1 >= w.s.sliceWidth) return 0;
        for (int pass = 0; pass < 2; pass++) begin
            very_flat = 1'b1;
            somewhat_flat = 1'b1;
            for (int c = 0; c < 4; c++) begin
                if (c < w.s.numComponents) begin
                    low_value = 99999;
                    high_value = -1;
                    for (int i = 0; i < 7; i++) begin
                        if ((pass == 0 && i < 4) || (pass == 1 && i >= 1)) begin
                            low_value = imin(low_value, orig_at(w, c, position + i));
                            high_value = imax(high_value, orig_at(w, c, position + i));
                        end
                    end
                    threshold = imax(cfg.flatness_det_thresh, 1 << qlevel(cfg, w.s, q, c));
                    if (high_value - low_value > threshold) somewhat_flat = 1'b0;
                    if (high_value - low_value > cfg.flatness_det_thresh) very_flat = 1'b0;
                end
            end
            if (very_flat) return 2;
            if (somewhat_flat) return 1;
            if (position + 2 >= w.s.sliceWidth) return 0;
        end
        return 0;
    endfunction

    function automatic int predict(input work_t w, input int component, input int previous_bank,
                                   input int position, input int prediction_type, input int level, input int unit_index);
        int a, b, c, d, e, fb, fc, fd, fe, base, bound;
        base = position / 3 * 3;
        a = curr_at(w, component, base - 1);
        c = prev_at(w, previous_bank, base - 1);
        b = prev_at(w, previous_bank, base);
        d = prev_at(w, previous_bank, base + 1);
        e = prev_at(w, previous_bank, base + 2);
        bound = (1 << level) / 2;
        fc = (prev_at(w, previous_bank, base - 2) + 2*c + b + 2) >>> 2;
        fb = (c + 2*b + d + 2) >>> 2;
        fd = (b + 2*d + e + 2) >>> 2;
        fe = (d + 2*e + prev_at(w, previous_bank, base + 3) + 2) >>> 2;
        c += clamp(fc - c, -bound, bound);
        b += clamp(fb - b, -bound, bound);
        d += clamp(fd - d, -bound, bound);
        e += clamp(fe - e, -bound, bound);
        if (base == 0) c = a;
        case (prediction_type)
            0: begin
                case (position % 3)
                    0: return clamp(a+b-c, imin(a,b), imax(a,b));
                    1: return clamp(a+d-c+sx(w.s.quantizedResidual[unit_index][0])*(1<<level),
                                    imin(imin(a,b),d), imax(imax(a,b),d));
                    default: return clamp(a+e-c+(sx(w.s.quantizedResidual[unit_index][0])+sx(w.s.quantizedResidual[unit_index][1]))*(1<<level),
                                          imin(imin(a,b),imin(d,e)), imax(imax(a,b),imax(d,e)));
                endcase
            end
            1: begin
                if (position % 3 == 1) a += sx(w.s.quantizedResidual[unit_index][0])*(1<<level);
                if (position % 3 == 2) a += (sx(w.s.quantizedResidual[unit_index][0])+sx(w.s.quantizedResidual[unit_index][1]))*(1<<level);
                return clamp(a, 0, (1 << sx(w.s.cpntBitDepth[component])) - 1);
            end
            default: return curr_at(w, component, imax(position - 1 - (prediction_type-2), -5));
        endcase
    endfunction

    function automatic int maximum_residual(input cfg_t cfg, input state_t s, input int c);
        return sx(s.cpntBitDepth[c]) - qlevel(cfg, s, s.primaryQp, c);
    endfunction

    function automatic int unit_required(input state_t s, input int u);
        int size;
        size = 0;
        for (int i = 0; i < 3; i++) size = imax(size, residual_size(sx(s.quantizedResidual[u][i])));
        return size;
    endfunction

    function automatic int estimated_bits(input cfg_t cfg, input work_t w);
        int maximum [0:3];
        int count, c, prediction_size, limit_bits;
        count = 0;
        for (int u = 0; u < 4; u++) begin
            maximum[u] = 0;
            if (u < w.s.unitsPerGroup) begin
                for (int i = 0; i < 3; i++) begin
                    if (w.s.hPos+i-2+sx(w.s.unitStartHPos[u]) < w.s.sliceWidth)
                        maximum[u] = imax(maximum[u], residual_size(sx(w.s.quantizedResidual[u][i])));
                end
                maximum[u] = imin(maximum[u], maximum_residual(cfg, w.s, sx(w.s.unitCType[u])));
            end
        end
        for (int u = 0; u < 4; u++) begin
            if (u < w.s.unitsPerGroup) begin
                c = sx(w.s.unitCType[u]);
                prediction_size = adjusted_size(cfg, w.s, u);
                limit_bits = maximum_residual(cfg, w.s, c);
                if (maximum[u] < prediction_size) count += 1+3*prediction_size;
                else if (maximum[u] == limit_bits && u != 0) count += maximum[u]-prediction_size+3*maximum[u];
                else count += 1+maximum[u]-prediction_size+3*maximum[u];
            end
        end
        if (maximum[0] < maximum_residual(cfg, w.s, 0) && w.s.prevIchSelected != 0) count++;
        return count;
    endfunction

    function automatic logic choose_ich(input cfg_t cfg, input work_t w, input int adjusted, input int escape_size);
        int ich_bits, p_bits, p_error, ich_error, err, c;
        p_error = 0;
        ich_error = 0;
        ich_bits = (w.s.prevIchSelected != 0 ? 1 : escape_size-adjusted) + 15;
        for (int u = 0; u < 4; u++) begin
            if (u < w.s.unitsPerGroup) begin
                c = sx(w.s.unitCType[u]);
                err = unit_required(w.s, u) >= maximum_residual(cfg, w.s, c) ? sx(w.s.maxMidError[u]) : sx(w.s.maxError[u]);
                p_error += bit_length(err);
                ich_error += bit_length(sx(w.s.maxIchError[u]));
            end
        end
        p_bits = estimated_bits(cfg, w);
        return (ich_bits+4*ich_error < p_bits+4*p_error) &&
               (flat_kind(cfg, w, w.s.hPos) != 2 || ich_error <= p_error);
    endfunction
endpackage
