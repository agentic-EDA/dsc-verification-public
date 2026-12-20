module dsce_pred_quant_recon (
    input  logic enable,
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    output dsce_types_pkg::work_t result
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;

    always_comb begin : prediction_datapath
        int c, level, kind, bank, original, predicted, residual, midpoint, mid_residual;
        int reconstructed, mid_reconstructed, error_value, limit_bits;
        c = 0;
        level = 0;
        kind = 0;
        bank = 0;
        original = 0;
        predicted = 0;
        residual = 0;
        midpoint = 0;
        mid_residual = 0;
        reconstructed = 0;
        mid_reconstructed = 0;
        error_value = 0;
        limit_bits = 0;
        result = request;
        if (enable) begin
            for (int u = 0; u < 4; u++) begin
                if (u < request.s.unitsPerGroup) begin
                    c = sx(request.s.unitCType[u]);
                    level = qlevel(cfg, request.s, request.qp, c);
                    bank = c;
                    kind = request.y == 0 ? 1 : request.m.pred_sel;
                    if (cfg.native_420 != 0 && c == 2) begin
                        bank = 2 + request.y % 2;
                        kind = request.y <= 1 ? 1 : 0;
                    end
                    predicted = predict(request, c, bank, request.x, kind, level, u);
                    original = orig_at(request, c, request.x);
                    residual = quantize(original - predicted, level);
                    midpoint = (1 << (sx(request.s.cpntBitDepth[c])-1)) +
                               (sx(request.s.leftRecon[c]) % (1 << level));
                    mid_residual = quantize(original - midpoint, level);
                    limit_bits = sx(request.s.cpntBitDepth[c]) - level;
                    // Equivalent to the reference's residual-size adjustment loop.
                    mid_residual = clamp(mid_residual, -(1 << (limit_bits-1)), (1 << (limit_bits-1))-1);
                    reconstructed = clamp(predicted + residual*(1 << level), 0, (1 << sx(request.s.cpntBitDepth[c]))-1);
                    mid_reconstructed = clamp(midpoint + mid_residual*(1 << level), 0, (1 << sx(request.s.cpntBitDepth[c]))-1);
                    result.s.quantizedResidual[u][request.sample_index] = residual;
                    result.s.quantizedResidualMid[u][request.sample_index] = mid_residual;
                    result.s.midpointRecon[u][request.sample_index] = mid_reconstructed;
                    result.m.curr[c][request.x-request.base+16] = reconstructed;
                    error_value = iabs(original - reconstructed);
                    if (cfg.full_ich_err_precision == 0) error_value = error_value >>> (cfg.bits_per_component-8);
                    result.s.maxError[u] = imax(sx(request.s.maxError[u]), error_value);
                    error_value = iabs(original - mid_reconstructed);
                    if (cfg.full_ich_err_precision == 0) error_value = error_value >>> (cfg.bits_per_component-8);
                    result.s.maxMidError[u] = imax(sx(request.s.maxMidError[u]), error_value);
                end
            end
        end
    end
endmodule
