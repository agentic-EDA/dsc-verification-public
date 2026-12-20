module dsce_cfg_pps #(
    parameter int MAX_WIDTH = 512,
    parameter int MAX_HEIGHT = 256,
    parameter int OUTPUT_CAPACITY = 131072
) (
    input  logic clk,
    input  logic rst_n,
    input  logic allow_config,
    input  logic cfg_valid,
    output logic cfg_ready,
    input  dsce_types_pkg::cfg_t cfg_input,
    output dsce_types_pkg::cfg_t cfg,
    output logic configured,
    output logic fault,
    output logic pps_valid,
    input  logic pps_ready,
    output logic [7:0] pps_data
);
    import dsce_types_pkg::*;
    logic [1023:0] packed_pps, pps_register;
    logic legal;
    int unsigned byte_index;
    int internal_width;
    always_comb begin
        internal_width = cfg_input.slice_width >>> int'(cfg_input.native_420 != 0 || cfg_input.native_422 != 0);
        legal = cfg_input.dsc_version_minor == 2 &&
                (cfg_input.bits_per_component == 8 || cfg_input.bits_per_component == 10 ||
                 cfg_input.bits_per_component == 12 || cfg_input.bits_per_component == 14 || cfg_input.bits_per_component == 16) &&
                cfg_input.slice_width > 0 && cfg_input.slice_width <= MAX_WIDTH &&
                cfg_input.slice_height > 0 && cfg_input.slice_height <= MAX_HEIGHT &&
                cfg_input.linebuf_depth >= 8 && cfg_input.linebuf_depth <= 16 &&
                cfg_input.bits_per_pixel >= 96 && cfg_input.bits_per_pixel <= 1023 &&
                cfg_input.native_420 + cfg_input.native_422 + cfg_input.simple_422 <= 1 &&
                cfg_input.pic_width > 0 && cfg_input.pic_width <= 65535 && cfg_input.pic_height > 0 && cfg_input.pic_height <= 65535 &&
                cfg_input.rc_model_size > cfg_input.initial_offset && cfg_input.initial_offset >= 0 && cfg_input.rc_model_size <= 65535 &&
                cfg_input.chunk_size > 0 && cfg_input.chunk_size <= 65535 && cfg_input.rcb_bits > 0 &&
                cfg_input.initial_xmit_delay >= 0 && cfg_input.initial_xmit_delay <= 1023 &&
                cfg_input.chunk_size == (internal_width*cfg_input.bits_per_pixel+127)/128 &&
                longint'(cfg_input.chunk_size)*longint'(cfg_input.slice_height) <= longint'(OUTPUT_CAPACITY) &&
                cfg_input.mux_word_size == (cfg_input.bits_per_component <= 10 ? 48 : 64);
        if (cfg_input.native_420 != 0 || cfg_input.native_422 != 0 || cfg_input.simple_422 != 0)
            legal &= cfg_input.convert_rgb == 0 && cfg_input.slice_width % 2 == 0 && cfg_input.pic_width % 2 == 0;
        if (cfg_input.native_420 != 0) legal &= cfg_input.slice_height % 2 == 0 && cfg_input.pic_height % 2 == 0;
        legal &= (cfg_input.native_420 == 0 || cfg_input.native_420 == 1) &&
                 (cfg_input.native_422 == 0 || cfg_input.native_422 == 1) &&
                 (cfg_input.simple_422 == 0 || cfg_input.simple_422 == 1) &&
                 (cfg_input.convert_rgb == 0 || cfg_input.convert_rgb == 1) &&
                 (cfg_input.vbr_enable == 0 || cfg_input.vbr_enable == 1) &&
                 (cfg_input.block_pred_enable == 0 || cfg_input.block_pred_enable == 1) &&
                 (cfg_input.full_ich_err_precision == 0 || cfg_input.full_ich_err_precision == 1);
        for (int i = 0; i < 15; i++) begin
            legal &= cfg_input.rc_range_parameters[i].range_min_qp >= 0 &&
                     cfg_input.rc_range_parameters[i].range_min_qp <= cfg_input.rc_range_parameters[i].range_max_qp &&
                     cfg_input.rc_range_parameters[i].range_max_qp <= 15+2*(cfg_input.bits_per_component-8) &&
                     cfg_input.rc_range_parameters[i].range_bpg_offset >= -32 && cfg_input.rc_range_parameters[i].range_bpg_offset <= 31;
            if (i < 14) begin
                legal &= $signed(cfg_input.rc_buf_thresh[i]) >= 0 &&
                         $signed(cfg_input.rc_buf_thresh[i]) <= cfg_input.rc_model_size && cfg_input.rc_buf_thresh[i][5:0] == 0;
                if (i > 0) legal &= cfg_input.rc_buf_thresh[i] >= cfg_input.rc_buf_thresh[i-1];
            end
        end
        packed_pps = '0;
        `include "dsce_pps_fields.svh"
    end
    assign cfg_ready = allow_config && !pps_valid;
    assign pps_data = pps_valid ? pps_register[1023-8*byte_index -: 8] : 8'd0;
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            cfg <= '0;
            configured <= 1'b0;
            fault <= 1'b0;
            pps_valid <= 1'b0;
            byte_index <= 0;
            pps_register <= '0;
        end else begin
            if (cfg_valid && cfg_ready) begin
                configured <= legal;
                fault <= !legal;
                if (legal) begin
                    cfg <= cfg_input;
                    pps_register <= packed_pps;
                    byte_index <= 0;
                    pps_valid <= 1'b1;
                end
            end else if (pps_valid && pps_ready) begin
                if (byte_index == 127) pps_valid <= 1'b0;
                else byte_index <= byte_index+1;
            end
        end
    end
endmodule
