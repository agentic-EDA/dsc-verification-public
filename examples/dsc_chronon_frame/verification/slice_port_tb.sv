module slice_port_tb (
    input logic clk, rst_n, start, line_full, prediction_valid, mux_push_ready,
    input logic mux_drained, drain_complete, output_drained, fault,
    input int width, height, native_422, native_420, vbr_enable,
    output dsce_types_pkg::phase_t phase,
    output logic [15:0] group_base, row,
    output logic [1:0] sample_index
);
    dsce_types_pkg::cfg_t cfg;
    always_comb begin
        cfg = '0;
        cfg.slice_width = width;
        cfg.slice_height = height;
        cfg.native_422 = native_422;
        cfg.native_420 = native_420;
        cfg.vbr_enable = vbr_enable;
    end
    dsce_slice_ctrl dut (.*);
endmodule
