module dsce_frame_top #(
    parameter int MAX_FRAME_WIDTH = 1920,
    parameter int MAX_SLICE_WIDTH = 512,
    parameter int MAX_BAND_HEIGHT = 24,
    parameter int MAX_CHUNK_BYTES = 1024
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
    output logic [31:0] out_data,
    output logic [3:0] out_keep,
    output logic chunk_valid,
    input  logic chunk_ready,
    output logic [15:0] chunk_bytes,
    output logic frame_done,
    output logic error_valid,
    output logic [7:0] error_code,
    output logic [1:0] recon_valid,
    output logic [0:1][0:3][31:0] recon_data,
    output logic [0:1][15:0] recon_x,
    output logic [0:1][15:0] recon_y,
    output logic [0:1][31:0] peak_core_output_bytes
);
    import dsce_types_pkg::*;
    typedef enum logic [2:0] {ENC_WAIT, ENC_BEGIN, ENC_SETUP, ENC_RUN, ENC_SEAL, ENC_FINISHED} encoder_phase_t;
    typedef enum logic [1:0] {CORE_IDLE, CORE_CONFIG, CORE_START, CORE_RUN} core_phase_t;
    cfg_t cfg, core_cfg [0:1];
    encoder_phase_t encoder_phase;
    core_phase_t core_phase [0:1];
    logic configured, cfg_fault, geometry_fault, controller_fault, frame_active, start, geometry_legal;
    logic [15:0] internal_frame_width, internal_slice_width;
    logic [1:0] input_full, output_ready_banks;
    logic [0:1][15:0] input_index, input_y;
    logic [15:0] next_encode_index, active_index, active_y;
    logic active_bank, half;
    logic input_ready, output_fault, output_band_done, output_band_bank;
    logic [1:0] read_valid, read_banks;
    logic [0:1][15:0] read_address;
    logic [0:1][63:0] read_data;
    logic [1:0] core_cfg_ready, core_start_ready, core_pixel_ready, core_done, cores_complete;
    logic [1:0] core_out_valid, core_out_ready, core_chunk_valid, core_error;
    logic [0:1][7:0] core_out_data, core_error_code;
    logic [0:1][15:0] core_chunk_data, core_chunk_index, core_pixel_x, core_pixel_y;
    logic [0:1][15:0] core_recon_x, core_recon_y;
    logic [0:1][31:0] core_peak;

    assign internal_frame_width = 16'(cfg.pic_width >>> int'(cfg.native_422 != 0 || cfg.native_420 != 0));
    assign internal_slice_width = 16'(cfg.slice_width >>> int'(cfg.native_422 != 0 || cfg.native_420 != 0));
    assign start_ready = !frame_active && configured && !pps_valid && !error_valid;
    assign start = start_valid && start_ready;
    assign pixel_ready = frame_active && !error_valid && input_ready;
    assign error_valid = cfg_fault || geometry_fault || controller_fault || output_fault || |core_error;
    assign error_code = cfg_fault || geometry_fault ? 8'd1 : output_fault ? 8'd4 :
                        core_error[0] ? 8'd16 + core_error_code[0] :
                        core_error[1] ? 8'd32 + core_error_code[1] : controller_fault ? 8'd63 : 8'd0;

    always_comb begin
        geometry_legal = 1'b0;
        if (cfg_payload.slice_height > 0) begin
            geometry_legal = cfg_payload.pic_width > 0 && cfg_payload.pic_width <= MAX_FRAME_WIDTH &&
                             cfg_payload.pic_width == 4 * cfg_payload.slice_width &&
                             cfg_payload.slice_height <= MAX_BAND_HEIGHT &&
                             cfg_payload.pic_height % cfg_payload.slice_height == 0 &&
                             cfg_payload.chunk_size <= MAX_CHUNK_BYTES;
        end
    end

    dsce_cfg_pps #(.MAX_WIDTH(MAX_SLICE_WIDTH), .MAX_HEIGHT(MAX_BAND_HEIGHT), .OUTPUT_CAPACITY(131072)) u_frame_cfg (
        .clk, .rst_n, .allow_config(!frame_active), .cfg_valid, .cfg_ready, .cfg_input(cfg_payload),
        .cfg, .configured, .fault(cfg_fault), .pps_valid, .pps_ready, .pps_data
    );
    dsce_band_input #(.MAX_FRAME_WIDTH(MAX_FRAME_WIDTH), .MAX_BAND_HEIGHT(MAX_BAND_HEIGHT)) u_input (
        .clk, .rst_n, .clear(start), .frame_width(internal_frame_width), .frame_height(16'(cfg.pic_height)),
        .band_height(16'(cfg.slice_height)), .in_valid(pixel_valid && pixel_ready), .in_ready(input_ready), .in_data(pixel_data),
        .band_full(input_full), .band_index(input_index), .band_y(input_y),
        .release_valid(frame_active && encoder_phase == ENC_SEAL), .release_bank(active_bank),
        .read_valid, .read_bank(read_banks), .read_address, .read_data
    );
    dsce_frame_output #(.MAX_BAND_HEIGHT(MAX_BAND_HEIGHT), .MAX_CHUNK_BYTES(MAX_CHUNK_BYTES)) u_output (
        .clk, .rst_n, .clear(start), .frame_height(16'(cfg.pic_height)), .slice_height(16'(cfg.slice_height)),
        .begin_band(frame_active && encoder_phase == ENC_BEGIN), .begin_bank(active_bank), .begin_index(active_index), .begin_y(active_y),
        .seal_band(frame_active && encoder_phase == ENC_SEAL), .seal_bank(active_bank),
        .write_valid(core_out_valid), .write_ready(core_out_ready), .write_bank({2{active_bank}}),
        .write_half({2{half}}), .write_data(core_out_data), .chunk_write(core_chunk_valid),
        .chunk_index(core_chunk_index), .chunk_size(core_chunk_data), .band_ready(output_ready_banks),
        .out_valid, .out_ready, .out_data, .out_keep, .chunk_valid, .chunk_ready, .chunk_bytes,
        .band_done(output_band_done), .band_done_bank(output_band_bank), .frame_done, .fault(output_fault)
    );

    for (genvar core = 0; core < 2; core++) begin : encoders
        always_comb begin
            core_cfg[core] = cfg;
            core_cfg[core].xstart = (int'(half) * 2 + core) * cfg.slice_width;
            core_cfg[core].ystart = int'(active_y);
        end
        assign read_banks[core] = active_bank;
        assign read_valid[core] = frame_active && core_phase[core] == CORE_RUN && core_pixel_y[core] < 16'(cfg.slice_height);
        assign recon_x[core] = 16'((int'(half)*2+core)*int'(internal_slice_width)) + core_recon_x[core];
        assign recon_y[core] = active_y + core_recon_y[core];
        dsce_top #(.MAX_WIDTH(MAX_SLICE_WIDTH), .MAX_HEIGHT(MAX_BAND_HEIGHT)) u_core (
            .clk, .rst_n, .cfg_valid(frame_active && core_phase[core] == CORE_CONFIG), .cfg_ready(core_cfg_ready[core]),
            .cfg_payload(core_cfg[core]), .start_valid(frame_active && core_phase[core] == CORE_START), .start_ready(core_start_ready[core]),
            .pixel_valid(read_valid[core]), .pixel_ready(core_pixel_ready[core]), .pixel_data(read_data[core]),
            .pps_valid(), .pps_ready(1'b1), .pps_data(),
            .out_valid(core_out_valid[core]), .out_ready(core_out_ready[core]), .out_data(core_out_data[core]),
            .chunk_valid(core_chunk_valid[core]), .chunk_ready(1'b1), .chunk_bytes(core_chunk_data[core]),
            .slice_done(core_done[core]), .error_valid(core_error[core]), .error_code(core_error_code[core]),
            .recon_valid(recon_valid[core]), .recon_data(recon_data[core]), .recon_x(core_recon_x[core]), .recon_y(core_recon_y[core]),
            .peak_output_bytes(core_peak[core])
        );
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            frame_active <= 1'b0;
            geometry_fault <= 1'b0;
            controller_fault <= 1'b0;
            encoder_phase <= ENC_WAIT;
            next_encode_index <= 0;
            active_index <= 0;
            active_y <= 0;
            active_bank <= 1'b0;
            half <= 1'b0;
            cores_complete <= '0;
            core_pixel_x <= '0;
            core_pixel_y <= '0;
            core_chunk_index <= '0;
            read_address <= '0;
            peak_core_output_bytes <= '0;
            for (int core = 0; core < 2; core++) core_phase[core] <= CORE_IDLE;
        end else begin
            if (cfg_valid && cfg_ready) geometry_fault <= !geometry_legal;
            if (start) begin
                frame_active <= 1'b1;
                controller_fault <= 1'b0;
                encoder_phase <= ENC_WAIT;
                next_encode_index <= 0;
                active_index <= 0;
                active_y <= 0;
                active_bank <= 1'b0;
                half <= 1'b0;
                cores_complete <= '0;
                core_pixel_x <= '0;
                core_pixel_y <= '0;
                core_chunk_index <= '0;
                read_address <= '0;
                peak_core_output_bytes <= '0;
                for (int core = 0; core < 2; core++) core_phase[core] <= CORE_IDLE;
            end else if (frame_active) begin
                if (frame_done) frame_active <= 1'b0;
                if (output_fault || |core_error) controller_fault <= 1'b1;
                for (int core = 0; core < 2; core++) begin
                    case (core_phase[core])
                        CORE_CONFIG: if (core_cfg_ready[core]) core_phase[core] <= CORE_START;
                        CORE_START: if (core_start_ready[core]) core_phase[core] <= CORE_RUN;
                        CORE_RUN: if (core_done[core]) begin
                            core_phase[core] <= CORE_IDLE;
                            cores_complete[core] <= 1'b1;
                            if (core_peak[core] > peak_core_output_bytes[core]) peak_core_output_bytes[core] <= core_peak[core];
                        end
                        default: begin end
                    endcase
                    if (read_valid[core] && core_pixel_ready[core]) begin
                        if (core_pixel_x[core] + 16'd1 == internal_slice_width) begin
                            core_pixel_x[core] <= 0;
                            core_pixel_y[core] <= core_pixel_y[core] + 1'b1;
                            read_address[core] <= read_address[core] + internal_frame_width - internal_slice_width + 16'd1;
                        end else begin
                            core_pixel_x[core] <= core_pixel_x[core] + 1'b1;
                            read_address[core] <= read_address[core] + 1'b1;
                        end
                    end
                    if (core_chunk_valid[core]) core_chunk_index[core] <= core_chunk_index[core] + 1'b1;
                end
                case (encoder_phase)
                    ENC_WAIT: begin
                        if (input_full[next_encode_index[0]] && input_index[next_encode_index[0]] == next_encode_index &&
                            !output_ready_banks[next_encode_index[0]]) begin
                            active_bank <= next_encode_index[0];
                            active_index <= next_encode_index;
                            active_y <= input_y[next_encode_index[0]];
                            half <= 1'b0;
                            encoder_phase <= ENC_BEGIN;
                        end
                    end
                    ENC_BEGIN: encoder_phase <= ENC_SETUP;
                    ENC_SETUP: begin
                        for (int core = 0; core < 2; core++) begin
                            core_phase[core] <= CORE_CONFIG;
                            core_pixel_x[core] <= 0;
                            core_pixel_y[core] <= 0;
                            core_chunk_index[core] <= 0;
                            read_address[core] <= 16'((int'(half)*2+core)*int'(internal_slice_width));
                        end
                        cores_complete <= '0;
                        encoder_phase <= ENC_RUN;
                    end
                    ENC_RUN: if (&cores_complete) begin
                        if (!half) begin
                            half <= 1'b1;
                            encoder_phase <= ENC_SETUP;
                        end else encoder_phase <= ENC_SEAL;
                    end
                    ENC_SEAL: begin
                        next_encode_index <= next_encode_index + 1'b1;
                        encoder_phase <= active_y + 16'(cfg.slice_height) == 16'(cfg.pic_height) ? ENC_FINISHED : ENC_WAIT;
                    end
                    ENC_FINISHED: begin end
                    default: controller_fault <= 1'b1;
                endcase
            end
        end
    end
endmodule
