module dsce_ich (
    input  logic enable,
    input  logic query_mode,
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    output dsce_types_pkg::work_t result
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;
    typedef logic [0:3][31:0] pixel_t;

    function automatic pixel_t history_lookup(input cfg_t cfg, input work_t w, input int entry, input int position);
        pixel_t p;
        int center, offset, bank;
        logic first_line;
        p = '0;
        first_line = w.y == 0 || (cfg.native_420 != 0 && w.y == 1);
        center = position / 3 * 3 + 1;
        center = cfg.native_420 != 0 || cfg.native_422 != 0 ?
                 clamp(center, 2, w.s.sliceWidth-3) : clamp(center, 3, w.s.sliceWidth-4);
        if (!first_line && entry >= 25) begin
            offset = (entry-25+1) >> 1;
            bank = 2 + w.y % 2;
            if (cfg.native_420 != 0) begin
                if ((entry-25) % 2 != 0) begin
                    p[0] = prev_at(w, 0, center+offset-2);
                    p[1] = prev_at(w, 1, center+offset-2);
                    p[2] = prev_at(w, bank, center+offset-2);
                end else begin
                    p[0] = prev_at(w, 1, center+offset-2);
                    p[1] = prev_at(w, 0, center+offset-1);
                    p[2] = prev_at(w, bank, center+offset-1);
                end
            end else if (cfg.native_422 != 0) begin
                if ((entry-25) % 2 != 0) begin
                    for (int c = 0; c < 4; c++) p[c] = prev_at(w, c, center+offset-2);
                end else begin
                    p[0] = prev_at(w, 3, center+offset-2);
                    p[1] = prev_at(w, 1, center+offset-1);
                    p[2] = prev_at(w, 2, center+offset-1);
                    p[3] = prev_at(w, 0, center+offset-1);
                end
            end else begin
                for (int c = 0; c < 3; c++) p[c] = prev_at(w, c, center+entry-28);
            end
        end else begin
            for (int c = 0; c < 4; c++) begin
                if (c < w.s.numComponents) p[c] = w.s.history_pixel[c][entry];
            end
        end
        return p;
    endfunction

    always_comb begin : indexed_history
        pixel_t pixel, candidate;
        int location, reserved, best, cost, minimum, delta, modified_qp, c;
        logic stop_search, equal_pixel, acceptable, any_hit;
        result = request;
        pixel = '0;
        candidate = '0;
        location = 0;
        reserved = 0;
        best = 0;
        cost = 0;
        minimum = 0;
        delta = 0;
        modified_qp = 0;
        c = 0;
        stop_search = 1'b0;
        equal_pixel = 1'b0;
        acceptable = 1'b0;
        any_hit = 1'b0;
        if (enable && !query_mode) begin
            if (request.x == 0) begin
                if (request.y == 0 || cfg.slice_width != cfg.pic_width) result.s.history_valid = '0;
            end else begin
                reserved = request.y == 0 || (cfg.native_420 != 0 && request.y == 1) ? 32 : 25;
                // Three serialized MRU updates are unrolled combinationally.
                for (int i = 0; i < 3; i++) begin
                    for (int k = 0; k < 4; k++) pixel[k] = curr_at(request, k, request.x-3+i);
                    location = reserved-1;
                    stop_search = 1'b0;
                    for (int j = 0; j < 32; j++) begin
                        if (j < reserved && !stop_search) begin
                            equal_pixel = 1'b1;
                            for (int k = 0; k < 4; k++) begin
                                if (k < request.s.numComponents && result.s.history_pixel[k][j] != pixel[k]) equal_pixel = 1'b0;
                            end
                            if (result.s.history_valid[j] == 0 || (equal_pixel && request.s.ichSelected != 0)) begin
                                location = j;
                                stop_search = 1'b1;
                            end
                        end
                    end
                    for (int k = 0; k < 4; k++) begin
                        if (k < request.s.numComponents) begin
                            for (int j = 31; j > 0; j--) begin
                                if (j <= location) result.s.history_pixel[k][j] = result.s.history_pixel[k][j-1];
                            end
                            result.s.history_pixel[k][0] = pixel[k];
                        end
                    end
                    result.s.history_valid[location] = 1;
                    result.s.history_valid[0] = 1;
                end
            end
        end else if (enable) begin
            result.s.origWithinQerr[request.sample_index] = 0;
            if (!(request.x == 0 && request.y == 0)) begin
                if ((cfg.native_420 == 0 && request.y > 0) || (cfg.native_420 != 0 && request.y > 1)) begin
                    for (int j = 25; j < 32; j++) result.s.history_valid[j] = 1;
                end
                modified_qp = imin(2*cfg.bits_per_component-1, request.s.primaryQp+2);
                minimum = 1 << 30;
                best = 0;
                for (int j = 0; j < 32; j++) begin
                    if (result.s.history_valid[j] != 0) begin
                        candidate = history_lookup(cfg, result, j, request.x);
                        acceptable = 1'b1;
                        cost = 0;
                        for (int k = 0; k < 4; k++) begin
                            if (k < request.s.numComponents) begin
                                delta = iabs(sx(candidate[k])-orig_at(request, k, request.x));
                                if (delta > (1 << qlevel(cfg, request.s, modified_qp, k))/2) acceptable = 1'b0;
                                if ((cfg.native_422 != 0 && (k == 0 || k == 3)) ||
                                    (cfg.native_422 == 0 && cfg.native_420 == 0 && k == 0)) cost += 2*delta;
                                else cost += delta;
                            end
                        end
                        any_hit |= acceptable;
                        if (minimum > cost) begin
                            minimum = cost;
                            best = j;
                        end
                    end
                end
                if (any_hit) begin
                    pixel = history_lookup(cfg, result, best, request.x);
                    result.s.origWithinQerr[request.sample_index] = 1;
                    result.s.ichLookup[request.sample_index] = best;
                    result.s.ichPixels[request.sample_index] = pixel;
                    for (int u = 0; u < 4; u++) begin
                        if (u < request.s.unitsPerGroup) begin
                            c = sx(request.s.unitCType[u]);
                            delta = iabs(sx(pixel[c])-orig_at(request, c, request.x));
                            if (cfg.full_ich_err_precision == 0) delta = delta >>> (cfg.bits_per_component-8);
                            result.s.maxIchError[u] = imax(sx(result.s.maxIchError[u]), delta);
                        end
                    end
                end
            end
        end
    end
endmodule
