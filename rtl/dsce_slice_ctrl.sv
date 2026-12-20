module dsce_slice_ctrl (
    input  logic clk,
    input  logic rst_n,
    input  logic start,
    input  dsce_types_pkg::cfg_t cfg,
    input  logic line_full,
    input  logic prediction_valid,
    input  logic mux_push_ready,
    input  logic mux_drained,
    input  logic drain_complete,
    input  logic output_drained,
    input  logic fault,
    output dsce_types_pkg::phase_t phase,
    output logic [15:0] group_base,
    output logic [15:0] row,
    output logic [1:0] sample_index
);
    import dsce_types_pkg::*;
    int width;
    assign width = cfg.slice_width >>> int'(cfg.native_422 != 0 || cfg.native_420 != 0);

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            phase <= IDLE;
            group_base <= 0;
            row <= 0;
            sample_index <= 0;
        end else if (fault) begin
            phase <= FAULT;
        end else begin
            case (phase)
                IDLE: if (start) begin
                    phase <= LOAD;
                    group_base <= 0;
                    row <= 0;
                    sample_index <= 0;
                end
                LOAD: if (line_full) phase <= GROUP_INIT;
                GROUP_INIT: if (row == 0 || prediction_valid) begin
                    sample_index <= 0;
                    phase <= PREDICT;
                end
                PREDICT: begin
                    if (sample_index == 2 || int'(group_base) + int'(sample_index) + 1 == width)
                        phase <= VLC_INIT;
                    else sample_index <= sample_index + 1'b1;
                end
                VLC_INIT: phase <= VLC_UNIT;
                VLC_UNIT: if (mux_push_ready) phase <= COMMIT;
                COMMIT: phase <= RATE;
                RATE: begin
                    if (int'(group_base) + 3 >= width) phase <= NEXT_LINE;
                    else begin
                        group_base <= group_base + 16'd3;
                        phase <= GROUP_INIT;
                    end
                end
                NEXT_LINE: begin
                    if (int'(row) + 1 == cfg.slice_height) phase <= FLUSH_WAIT;
                    else begin
                        row <= row + 1'b1;
                        group_base <= 0;
                        phase <= LOAD;
                    end
                end
                FLUSH_WAIT: if (mux_drained) phase <= cfg.vbr_enable != 0 ? VBR_DRAIN : FINALIZE;
                VBR_DRAIN: if (drain_complete) phase <= FINALIZE;
                FINALIZE: phase <= OUTPUT_DATA;
                OUTPUT_DATA: if (output_drained) phase <= COMPLETE;
                COMPLETE: phase <= IDLE;
                FAULT: phase <= FAULT;
                default: phase <= FAULT;
            endcase
        end
    end
endmodule
