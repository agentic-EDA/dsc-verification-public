module dsce_line_buffer #(
    parameter int MAX_WIDTH = 512
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear_slice,
    input  dsce_types_pkg::cfg_t cfg,
    input  logic commit_valid,
    input  logic [15:0] commit_base,
    input  logic [1:0] commit_count,
    input  logic [0:2][0:3][31:0] commit_samples,
    input  logic advance_line,
    input  int signed read_base,
    input  int signed bp_base,
    output logic [0:3][0:31][31:0] current_window,
    output logic [0:4][0:31][31:0] previous_window,
    output logic [0:4][0:31][31:0] bp_window
);
    import dsce_math_pkg::*;
    localparam int RAW_GROUPS = (MAX_WIDTH + 5) / 3;
    localparam int REF_GROUPS = (MAX_WIDTH + 2) / 3;

    logic [MAX_WIDTH+2:0] current_valid;
    logic write_bank;
    logic [1:0] reference_valid;
    logic [1:0] chroma_even, chroma_odd, chroma_write;
    logic [2:0] chroma_valid;
    logic [15:0] row;
    logic [0:3][0:2][0:31][31:0] reference_reads, bp_reads;
    int depth [0:3];
    int width;

    always_comb begin
        width = cfg.slice_width >>> int'(cfg.native_420 != 0 || cfg.native_422 != 0);
        for (int c = 0; c < 4; c++)
            depth[c] = cfg.bits_per_component +
                       int'(cfg.convert_rgb != 0 && cfg.bits_per_component != 16 && (c == 1 || c == 2));
    end

    always_ff @(posedge clk) begin
        if (!rst_n || clear_slice) begin
            current_valid <= '0;
            reference_valid <= '0;
            write_bank <= 1'b0;
            chroma_even <= 2'd0;
            chroma_odd <= 2'd1;
            chroma_write <= 2'd2;
            chroma_valid <= '0;
            row <= '0;
        end else begin
            if (commit_valid) begin
                for (int i = 0; i < 3; i++) begin
                    if (i < int'(commit_count) && int'(commit_base) + i < MAX_WIDTH + 3)
                        current_valid[int'(commit_base) + i] <= 1'b1;
                end
            end
            if (advance_line) begin
                reference_valid[write_bank] <= 1'b1;
                write_bank <= !write_bank;
                if (cfg.native_420 != 0) begin
                    chroma_valid[chroma_write] <= 1'b1;
                    if (!row[0]) begin
                        chroma_even <= chroma_write;
                        chroma_write <= chroma_even;
                    end else begin
                        chroma_odd <= chroma_write;
                        chroma_write <= chroma_odd;
                    end
                end
                row <= row + 1'b1;
            end
        end
    end

    for (genvar channel = 0; channel < 4; channel++) begin : component_banks
        // One word contains the three samples of a coding group.
        logic [47:0] current_memory [0:RAW_GROUPS-1];
        logic [47:0] quantized_word;
        logic [1:0] selected_write;
        localparam int BANKS = channel == 2 ? 3 : 2;

        assign selected_write = channel == 2 && cfg.native_420 != 0 ? chroma_write : {1'b0, write_bank};

        always_comb begin
            quantized_word = '0;
            for (int i = 0; i < 3; i++)
                quantized_word[47-i*16 -: 16] =
                    16'(line_sample(cfg, depth[channel], sx(commit_samples[i][channel])));
        end

        always_ff @(posedge clk) begin
            if (rst_n && !clear_slice && commit_valid && int'(commit_base) / 3 < RAW_GROUPS) begin
                for (int i = 0; i < 3; i++) begin
                    if (i < int'(commit_count))
                        current_memory[int'(commit_base)/3][47-i*16 -: 16] <= commit_samples[i][channel][15:0];
                end
            end
        end

        always_comb begin : read_current
            int address;
            address = 0;
            for (int i = 0; i < 32; i++) begin
                address = read_base - 16 + i;
                current_window[channel][i] = 32'(1 << (depth[channel] - 1));
                if (address >= 0 && address < MAX_WIDTH + 3 && current_valid[address])
                    current_window[channel][i] =
                        {16'd0, 16'(current_memory[address/3] >> ((2-address%3)*16))};
            end
        end

        for (genvar bank = 0; bank < BANKS; bank++) begin : reference_banks
            logic [47:0] memory [0:REF_GROUPS-1];

            always_ff @(posedge clk) begin
                if (rst_n && !clear_slice && commit_valid && selected_write == 2'(bank) &&
                    int'(commit_base) < width && (channel < 3 || cfg.native_422 != 0))
                    memory[int'(commit_base)/3] <= quantized_word;
            end

            always_comb begin : read_reference
                int address, bp_address;
                address = 0;
                bp_address = 0;
                for (int i = 0; i < 32; i++) begin
                    address = clamp(read_base - 16 + i, 0, imax(0, width - 1));
                    bp_address = clamp(bp_base - 16 + i, 0, imax(0, width - 1));
                    reference_reads[channel][bank][i] = '0;
                    bp_reads[channel][bank][i] = '0;
                    if (address < MAX_WIDTH)
                        reference_reads[channel][bank][i] = {16'd0, 16'(memory[address/3] >> ((2-address%3)*16))};
                    if (bp_address < MAX_WIDTH)
                        bp_reads[channel][bank][i] = {16'd0, 16'(memory[bp_address/3] >> ((2-bp_address%3)*16))};
                end
            end
        end
        if (BANKS == 2) begin : unused_bank
            assign reference_reads[channel][2] = '0;
            assign bp_reads[channel][2] = '0;
        end
    end

    always_comb begin : select_references
        int channel, bank, sample_depth;
        logic valid_reference;
        channel = 0;
        bank = 0;
        sample_depth = cfg.bits_per_component;
        valid_reference = 1'b0;
        previous_window = '0;
        bp_window = '0;
        for (int c = 0; c < 5; c++) begin
            channel = imin(c, 3);
            bank = int'(!write_bank);
            sample_depth = cfg.bits_per_component;
            if (c < 4) sample_depth = depth[c];
            valid_reference = reference_valid[bank] && (c < 3 || (c == 3 && cfg.native_422 != 0));
            if (cfg.native_420 != 0 && (c == 2 || c == 3)) begin
                channel = 2;
                bank = c == 2 ? int'(chroma_even) : int'(chroma_odd);
                valid_reference = chroma_valid[bank];
            end
            for (int i = 0; i < 32; i++) begin
                previous_window[c][i] = 32'(1 << (sample_depth - 1));
                bp_window[c][i] = 32'(1 << (sample_depth - 1));
                if (valid_reference) begin
                    previous_window[c][i] = reference_reads[channel][bank][i];
                    bp_window[c][i] = bp_reads[channel][bank][i];
                end
            end
        end
    end
endmodule
