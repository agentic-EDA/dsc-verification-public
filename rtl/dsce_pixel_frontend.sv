module dsce_pixel_frontend (
    input  dsce_types_pkg::cfg_t cfg,
    input  logic [0:3][15:0] pixels,
    output logic [0:3][31:0] samples
);
    import dsce_math_pkg::*;
    always_comb begin
        int co, cg, temporary_value, half;
        co = 0;
        cg = 0;
        temporary_value = 0;
        half = 1 << (cfg.bits_per_component-1);
        for (int c = 0; c < 4; c++) samples[c] = {16'd0, pixels[c]};
        if (cfg.convert_rgb != 0) begin
            co = int'(pixels[0])-int'(pixels[2]);
            temporary_value = int'(pixels[2])+(co >>> 1);
            cg = int'(pixels[1])-temporary_value;
            samples[0] = temporary_value+(cg >>> 1);
            if (cfg.bits_per_component == 16) begin
                samples[1] = imin(65535, ((co+1) >>> 1)+half);
                samples[2] = imin(65535, ((cg+1) >>> 1)+half);
            end else begin
                samples[1] = co+2*half;
                samples[2] = cg+2*half;
            end
        end
    end
endmodule
