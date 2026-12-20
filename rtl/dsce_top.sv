module dsce_top #(
    parameter int MAX_WIDTH = 512,
    parameter int MAX_HEIGHT = 256,
    parameter int OUTPUT_CAPACITY = 131072,
    parameter int OUTPUT_FIFO_BYTES = 4096
) (
    input  logic clk,
    input  logic rst_n,
    input  logic cfg_valid,
    output logic cfg_ready,
    input  dsce_types_pkg::cfg_t cfg_payload,
    input  logic start_valid,
    output logic start_ready,
    input  logic pixel_valid,
    output logic pixel_ready,
    input  logic [0:3][15:0] pixel_data,
    output logic pps_valid,
    input  logic pps_ready,
    output logic [7:0] pps_data,
    output logic out_valid,
    input  logic out_ready,
    output logic [7:0] out_data,
    output logic chunk_valid,
    input  logic chunk_ready,
    output logic [15:0] chunk_bytes,
    output logic slice_done,
    output logic error_valid,
    output logic [7:0] error_code,
    output logic recon_valid,
    output logic [0:3][31:0] recon_data,
    output logic [15:0] recon_x,
    output logic [15:0] recon_y,
    output logic [31:0] peak_output_bytes
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;

    cfg_t cfg;
    phase_t phase;
    work_t work_q, preparation, history_result, pqr_result, flat_result, ich_result;
    work_t init_result, zero_request, zero_result, decision_unused;
    work_t rest_request [1:3], rest_result [1:3];
    work_t group_result, mode_result, offset_result, rate_result;
    code_t zero_code, code_q, rest_code [1:3], group_code;
    work_t bp_request, bp_result;
    state_t bp_state;
    logic [15:0] group_base, row, pixel_line, bp_x;
    logic [1:0] sample_index;
    logic [15:0] internal_width;
    logic configured, cfg_fault, start, line_full, input_ready;
    logic group_ready, sample_last, ich_preferred;
    logic bp_active, prediction_valid, bp_clear_line;
    logic [3:0] prediction;
    logic [0:3][31:0] input_samples;
    logic [0:3][0:31][31:0] original_window, current_window;
    logic [0:4][0:31][31:0] previous_window, bp_window;
    logic [0:2][0:3][31:0] commit_samples, recon_samples;
    logic [1:0] recon_count, recon_index;
    logic [15:0] recon_base, recon_row;
    logic mux_push_ready, mux_valid, mux_ready, mux_drained, mux_fault, mux_flush;
    logic [0:3][63:0] mux_bits;
    logic [63:0] mux_data;
    logic [3:0] mux_bytes_valid;
    logic [31:0] mux_bytes, written_bytes, final_bytes;
    logic output_drained, output_fault, chunk_write;
    logic [15:0] chunk_index, chunk_size;
    logic [1:0] rc_operation;
    int chunk_sum;

    assign start_ready = phase == IDLE && configured && !pps_valid && !cfg_fault;
    assign start = start_valid && start_ready;
    assign internal_width = 16'(cfg.slice_width >>> int'(cfg.native_422 != 0 || cfg.native_420 != 0));
    assign pixel_ready = phase != IDLE && phase != COMPLETE && phase != FAULT && input_ready;
    assign group_ready = phase == GROUP_INIT && (row == 0 || prediction_valid);
    assign sample_last = sample_index == 2 || int'(group_base) + int'(sample_index) + 1 == int'(internal_width);
    assign slice_done = phase == COMPLETE;
    assign error_valid = cfg_fault || mux_fault || output_fault || work_q.s.errorOccurred != 0 || phase == FAULT;
    assign error_code = cfg_fault ? 8'd1 : mux_fault ? 8'd2 : output_fault ? 8'd3 : error_valid ? 8'd4 : 8'd0;
    assign bp_clear_line = phase == NEXT_LINE && int'(row) + 1 < cfg.slice_height;
    assign mux_flush = phase == FLUSH_WAIT || phase == VBR_DRAIN || phase == FINALIZE || phase == OUTPUT_DATA || phase == COMPLETE;
    assign rc_operation = phase == VBR_DRAIN ? 2'd2 : 2'd1;

    dsce_cfg_pps #(.MAX_WIDTH(MAX_WIDTH), .MAX_HEIGHT(MAX_HEIGHT), .OUTPUT_CAPACITY(OUTPUT_CAPACITY)) u_cfg (
        .clk, .rst_n, .allow_config(phase == IDLE), .cfg_valid, .cfg_ready,
        .cfg_input(cfg_payload), .cfg, .configured, .fault(cfg_fault), .pps_valid, .pps_ready, .pps_data
    );
    dsce_slice_ctrl u_control (
        .clk, .rst_n, .start, .cfg, .line_full, .prediction_valid, .mux_push_ready, .mux_drained,
        .drain_complete(work_q.s.chunkCount >= cfg.slice_height-1),
        .output_drained(output_drained && !pps_valid), .fault(error_valid), .phase, .group_base, .row, .sample_index
    );
    dsce_pixel_frontend u_frontend (.cfg, .pixels(pixel_data), .samples(input_samples));
    dsce_pixel_buffer #(.MAX_WIDTH(MAX_WIDTH)) u_pixels (
        .clk, .rst_n, .clear_slice(start), .release_line(phase == NEXT_LINE),
        .line_width(internal_width), .slice_height(16'(cfg.slice_height)),
        .in_valid(pixel_valid && pixel_ready), .in_ready(input_ready), .in_samples(input_samples),
        .read_base(int'(group_base)), .window_data(original_window), .line_full, .line_index(pixel_line)
    );
    dsce_line_buffer #(.MAX_WIDTH(MAX_WIDTH)) u_lines (
        .clk, .rst_n, .clear_slice(start), .cfg, .commit_valid(phase == COMMIT),
        .commit_base(group_base), .commit_count(2'(work_q.valid_samples)), .commit_samples,
        .advance_line(phase == NEXT_LINE), .read_base(int'(group_base)), .bp_base(int'(bp_x)/3*3),
        .current_window, .previous_window, .bp_window
    );
    dsce_bp_search #(.MAX_WIDTH(MAX_WIDTH)) u_bp (
        .clk, .rst_n, .clear(start), .clear_line(bp_clear_line), .enable(bp_active), .cfg,
        .request(bp_request), .read_group(16'(int'(group_base)/3)), .prediction, .prediction_valid, .result(bp_result)
    );
    dsce_ich u_history (.enable(group_ready), .query_mode(1'b0), .cfg, .request(preparation), .result(history_result));
    dsce_pred_quant_recon u_pqr (.enable(phase == PREDICT), .cfg, .request(work_q), .result(pqr_result));
    dsce_flatness u_flat (.enable(phase == PREDICT && sample_last), .cfg, .request(pqr_result), .result(flat_result));
    dsce_ich u_ich (.enable(phase == PREDICT), .query_mode(1'b1), .cfg, .request(flat_result), .result(ich_result));
    dsce_entropy u_entropy_init (.enable(phase == VLC_INIT), .initialize_group(1'b1), .ich_preferred(1'b0),
        .cfg, .request(work_q), .result(init_result), .code());
    dsce_mode_select u_decision (.enable(1'b0), .decide_enable(phase == VLC_INIT), .cfg,
        .request(zero_request), .result(decision_unused), .ich_preferred);
    dsce_entropy u_entropy_zero (.enable(phase == VLC_INIT), .initialize_group(1'b0), .ich_preferred,
        .cfg, .request(zero_request), .result(zero_result), .code(zero_code));
    for (genvar unit_index = 1; unit_index < 4; unit_index++) begin : parallel_entropy
        always_comb begin
            rest_request[unit_index] = work_q;
            rest_request[unit_index].unit_index = unit_index;
        end
        dsce_entropy u_entropy (.enable(phase == VLC_UNIT && unit_index < work_q.s.unitsPerGroup),
            .initialize_group(1'b0), .ich_preferred(1'b0), .cfg,
            .request(rest_request[unit_index]), .result(rest_result[unit_index]), .code(rest_code[unit_index]));
    end
    dsce_mode_select u_mode (.enable(phase == COMMIT), .decide_enable(1'b0), .cfg,
        .request(work_q), .result(mode_result), .ich_preferred());
    dsce_rate_control u_offset (.enable(phase == COMMIT), .operation(2'd0), .cfg,
        .request(mode_result), .result(offset_result));
    dsce_rate_control u_rate (.enable(phase == RATE || (phase == VBR_DRAIN && work_q.s.chunkCount < cfg.slice_height-1)),
        .operation(rc_operation), .cfg, .request(work_q), .result(rate_result));
    dsce_substream_mux u_mux (
        .clk, .rst_n, .clear(start), .cfg, .max_se_size(work_q.s.maxSeSize),
        .push_valid(phase == VLC_UNIT), .push_ready(mux_push_ready), .push_bits(mux_bits), .push_length(group_code.length),
        .flush(mux_flush), .drained(mux_drained), .quiescent(), .completed_count(),
        .out_valid(mux_valid), .out_ready(mux_ready),
        .out_data(mux_data), .out_bytes(mux_bytes_valid), .byte_count(mux_bytes), .fault(mux_fault)
    );
    dsce_output_buffer #(.CAPACITY(OUTPUT_FIFO_BYTES), .MAX_HEIGHT(MAX_HEIGHT)) u_output (
        .clk, .rst_n, .clear(start), .in_valid(mux_valid), .in_ready(mux_ready), .in_data(mux_data), .in_bytes(mux_bytes_valid),
        .chunk_write, .chunk_index, .chunk_size, .seal(phase == FINALIZE), .seal_bytes(final_bytes),
        .seal_chunks(16'(cfg.slice_height)), .vbr(cfg.vbr_enable != 0), .cbr_chunk_size(16'(cfg.chunk_size)),
        .out_valid, .out_ready, .out_data, .chunk_valid, .chunk_ready, .chunk_data(chunk_bytes),
        .drained(output_drained), .fault(output_fault), .written_bytes, .high_watermark(peak_output_bytes)
    );

    always_comb begin : group_inputs
        preparation = '0;
        preparation.s = work_q.s;
        preparation.s.primaryQp = work_q.s.prevQp;
        preparation.s.maxError = '0;
        preparation.s.maxMidError = '0;
        preparation.s.maxIchError = '0;
        preparation.s.vPos = int'(row);
        for (int i = 0; i < 3; i++) preparation.s.origWithinQerr[i] = 1;
        preparation.x = int'(group_base);
        preparation.y = int'(row);
        preparation.base = int'(group_base);
        preparation.qp = preparation.s.primaryQp;
        preparation.next_quant = preparation.s.stQp;
        preparation.valid_samples = imin(3, int'(internal_width) - int'(group_base));
        preparation.m.orig = original_window;
        preparation.m.curr = current_window;
        preparation.m.prev = previous_window;
        preparation.m.pred_sel = int'(prediction);
        if (cfg.native_422 != 0) begin
            for (int i = 0; i < 32; i++) begin
                if (int'(group_base) + i >= int'(internal_width))
                    preparation.m.orig[0][i] = original_window[3][i];
            end
        end
        zero_request = init_result;
        zero_request.unit_index = 0;
        zero_request.s.hPos = int'(group_base) + 2;
        for (int i = 0; i < 3; i++)
            if (i >= work_q.valid_samples) zero_request.s.ichLookup[i] = work_q.s.ichLookup[work_q.valid_samples-1];
        group_result = work_q;
        group_code = code_q;
        for (int u = 1; u < 4; u++) begin
            if (u < work_q.s.unitsPerGroup) begin
                group_result.s.numBits += rest_result[u].s.numBits - work_q.s.numBits;
                group_result.s.midpointSelected[u] = rest_result[u].s.midpointSelected[u];
                group_result.s.predictedSize[u] = rest_result[u].s.predictedSize[u];
                group_result.s.rcSizeUnit[u] = rest_result[u].s.rcSizeUnit[u];
                for (int ssp = 0; ssp < 4; ssp++) begin
                    group_code.bits[ssp] |= rest_code[u].bits[ssp];
                    group_code.length[ssp] = sx(group_code.length[ssp]) + sx(rest_code[u].length[ssp]);
                end
            end
        end
        group_result.s.bufferFullness += group_result.s.numBits - work_q.s.prevNumBits;
        group_result.s.codedGroupSize = group_result.s.numBits - work_q.s.prevNumBits;
        group_result.s.prevPrimaryQp = work_q.s.primaryQp;
        group_result.s.groupCountLine++;
        for (int c = 0; c < 4; c++) begin
            mux_bits[c] = group_code.bits[c][63:0];
            for (int i = 0; i < 3; i++) commit_samples[i][c] = mode_result.m.curr[c][16+i];
        end
        bp_request = '0;
        bp_request.s = bp_state;
        bp_request.x = int'(bp_x);
        bp_request.base = int'(bp_x) / 3 * 3;
        bp_request.m.prev = bp_window;
        chunk_write = 1'b0;
        chunk_index = 0;
        chunk_size = 0;
        if ((phase == RATE || phase == VBR_DRAIN) && rate_result.s.chunkCount > work_q.s.chunkCount) begin
            chunk_write = cfg.vbr_enable != 0;
            chunk_index = 16'(work_q.s.chunkCount);
            chunk_size = 16'(rate_result.s.last_chunk_size);
        end
        if (phase == FINALIZE && cfg.vbr_enable != 0) begin
            chunk_write = 1'b1;
            chunk_index = 16'(cfg.slice_height - 1);
            chunk_size = 16'(imax(0, int'(mux_bytes) - chunk_sum));
        end
        final_bytes = cfg.vbr_enable != 0 ? 32'(imax(int'(mux_bytes), chunk_sum)) : 32'(cfg.chunk_size * cfg.slice_height);
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            work_q <= '0;
            code_q <= '0;
            chunk_sum <= 0;
            bp_state <= '0;
            bp_active <= 1'b0;
            bp_x <= 0;
            recon_count <= 0;
            recon_index <= 0;
            recon_samples <= '0;
            recon_base <= 0;
            recon_row <= 0;
        end else if (start) begin
            work_q <= '0;
            work_q.s <= initial_state(cfg);
            code_q <= '0;
            chunk_sum <= 0;
            bp_state <= initial_state(cfg);
            bp_active <= 1'b0;
            bp_x <= 0;
            recon_count <= 0;
            recon_index <= 0;
        end else begin
            if (bp_clear_line) begin
                bp_active <= 1'b1;
                bp_x <= 0;
            end else if (bp_active) begin
                bp_state <= bp_result.s;
                if (bp_x + 16'd1 == internal_width) bp_active <= 1'b0;
                else bp_x <= bp_x + 1'b1;
            end
            if (recon_count != 0) begin
                recon_count <= recon_count - 1'b1;
                recon_index <= recon_index + 1'b1;
            end
            case (phase)
                GROUP_INIT: if (group_ready) work_q <= history_result;
                PREDICT: begin
                    work_q <= ich_result;
                    if (!sample_last) begin
                        work_q.x <= work_q.x + 1;
                        work_q.sample_index <= work_q.sample_index + 1;
                    end
                end
                VLC_INIT: begin
                    work_q <= zero_result;
                    code_q <= zero_code;
                end
                VLC_UNIT: if (mux_push_ready) work_q <= group_result;
                COMMIT: begin
                    work_q <= offset_result;
                    work_q.s.groupCount <= work_q.s.groupCount + 1;
                    recon_samples <= commit_samples;
                    recon_count <= 2'(work_q.valid_samples);
                    recon_index <= 0;
                    recon_base <= group_base;
                    recon_row <= row;
                end
                RATE: begin
                    work_q <= rate_result;
                    work_q.s.quantizedResidual <= '0;
                    work_q.s.quantizedResidualMid <= '0;
                    work_q.s.midpointSelected <= '0;
                end
                NEXT_LINE: work_q.s.groupCountLine <= 0;
                VBR_DRAIN: if (work_q.s.chunkCount < cfg.slice_height - 1) work_q <= rate_result;
                FINALIZE: begin
                    if (work_q.s.bufferFullness > ((cfg.initial_xmit_delay * cfg.bits_per_pixel) >>> 4) ||
                        (cfg.vbr_enable != 0 && work_q.s.chunkCount > cfg.slice_height - 1))
                        work_q.s.errorOccurred <= 1;
                end
                default: begin end
            endcase
            if (chunk_write && phase != FINALIZE && int'(chunk_index) < cfg.slice_height-1)
                chunk_sum <= chunk_sum + int'(chunk_size);
        end
    end

    always_comb begin : reconstructed_pixel
        int co, cg, temporary_value, maximum;
        recon_valid = recon_count != 0;
        recon_x = recon_base + 16'(recon_index);
        recon_y = recon_row;
        recon_data = recon_samples[recon_index];
        maximum = (1 << cfg.bits_per_component) - 1;
        co = sx(recon_data[1]) - (1 << cfg.bits_per_component);
        cg = sx(recon_data[2]) - (1 << cfg.bits_per_component);
        if (cfg.bits_per_component == 16) begin
            co = (sx(recon_data[1]) - 32768) * 2;
            cg = (sx(recon_data[2]) - 32768) * 2;
        end
        temporary_value = sx(recon_data[0]) - (cg >>> 1);
        if (cfg.convert_rgb != 0) begin
            recon_data[0] = clamp(co + temporary_value - (co >>> 1), 0, maximum);
            recon_data[1] = clamp(cg + temporary_value, 0, maximum);
            recon_data[2] = clamp(temporary_value - (co >>> 1), 0, maximum);
        end
    end
endmodule
