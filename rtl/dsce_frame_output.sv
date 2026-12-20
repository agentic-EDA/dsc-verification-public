module dsce_frame_output #(
    parameter int MAX_BAND_HEIGHT = 24,
    parameter int MAX_CHUNK_BYTES = 1024
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear,
    input  logic [15:0] frame_height,
    input  logic [15:0] slice_height,
    input  logic begin_band,
    input  logic begin_bank,
    input  logic [15:0] begin_index,
    input  logic [15:0] begin_y,
    input  logic seal_band,
    input  logic seal_bank,
    input  logic [1:0] write_valid,
    output logic [1:0] write_ready,
    input  logic [1:0] write_bank,
    input  logic [1:0] write_half,
    input  logic [0:1][7:0] write_data,
    input  logic [1:0] chunk_write,
    input  logic [0:1][15:0] chunk_index,
    input  logic [0:1][15:0] chunk_size,
    output logic [1:0] band_ready,
    output logic out_valid,
    input  logic out_ready,
    output logic [31:0] out_data,
    output logic [3:0] out_keep,
    output logic chunk_valid,
    input  logic chunk_ready,
    output logic [15:0] chunk_bytes,
    output logic band_done,
    output logic band_done_bank,
    output logic frame_done,
    output logic fault
);
    localparam int SLICE_BYTES = MAX_BAND_HEIGHT * MAX_CHUNK_BYTES;
    localparam int WORDS = (SLICE_BYTES + 3) / 4;
    logic [0:1][0:3][15:0] write_count, chunk_count;
    logic [0:1][0:3][31:0] chunk_sum;
    logic [0:1][0:3] storage_fault;
    logic controller_fault;
    logic [0:1][15:0] bank_index, bank_y;
    logic read_bank;
    logic [15:0] next_index, read_row, chunk_position;
    logic [1:0] read_column;
    logic [0:3][31:0] payload_position;
    logic [0:1][0:3][63:0] word_views;
    logic [0:1][0:3][15:0] chunk_views;
    logic [63:0] selected_word;
    logic metadata_sent, active, advance_chunk;
    logic [2:0] take_bytes;

    assign fault = controller_fault || |storage_fault;
    assign active = band_ready[read_bank] && bank_index[read_bank] == next_index;
    assign chunk_bytes = chunk_views[read_bank][read_column];
    assign take_bytes = chunk_position >= chunk_bytes ? 3'd0 :
                        (int'(chunk_bytes) - int'(chunk_position) >= 4 ? 3'd4 : 3'(chunk_bytes-chunk_position));
    assign selected_word = word_views[read_bank][read_column] << ((payload_position[read_column]%4)*8);
    assign out_data = selected_word[63:32];
    assign out_keep = 4'hf << (4-int'(take_bytes));
    assign out_valid = active && take_bytes != 0;
    assign chunk_valid = active && !metadata_sent;
    assign advance_chunk = active && (metadata_sent || (chunk_valid && chunk_ready)) &&
                           (chunk_position == chunk_bytes ||
                            (out_valid && out_ready && int'(chunk_position)+int'(take_bytes) == int'(chunk_bytes)));
    assign band_done = advance_chunk && read_column == 3 && read_row + 16'd1 == slice_height;
    assign band_done_bank = read_bank;
    assign frame_done = band_done && bank_y[read_bank] + slice_height == frame_height;

    for (genvar core = 0; core < 2; core++) begin : input_capacity
        assign write_ready[core] = !fault && !band_ready[write_bank[core]] &&
            int'(write_count[write_bank[core]][int'(write_half[core])*2+core]) < SLICE_BYTES;
    end

    for (genvar bank = 0; bank < 2; bank++) begin : output_banks
        for (genvar column = 0; column < 4; column++) begin : slice_banks
            localparam int CORE = column % 2;
            logic [31:0] memory [0:WORDS-1];
            logic [15:0] chunks [0:MAX_BAND_HEIGHT-1];
            logic [MAX_BAND_HEIGHT-1:0] seen_chunks;
            logic selected, push, metadata_write;
            int read_word;

            assign selected = write_bank[CORE] == 1'(bank) && write_half[CORE] == 1'(column/2);
            assign push = selected && write_valid[CORE] && write_ready[CORE];
            assign metadata_write = selected && chunk_write[CORE];
            always_comb begin
                read_word = int'(payload_position[column] >> 2);
                word_views[bank][column] = '0;
                if (read_word < WORDS) word_views[bank][column][63:32] = memory[read_word];
                if (read_word + 1 < WORDS) word_views[bank][column][31:0] = memory[read_word+1];
                chunk_views[bank][column] = int'(read_row) < MAX_BAND_HEIGHT ? chunks[int'(read_row)] : 16'd0;
            end
            always_ff @(posedge clk) begin
                if (!rst_n || clear || (begin_band && begin_bank == 1'(bank))) begin
                    write_count[bank][column] <= 0;
                    chunk_count[bank][column] <= 0;
                    chunk_sum[bank][column] <= 0;
                    seen_chunks <= '0;
                    storage_fault[bank][column] <= 1'b0;
                end else begin
                    if (push) begin
                        memory[int'(write_count[bank][column])/4][31-(int'(write_count[bank][column])%4)*8 -: 8] <= write_data[CORE];
                        write_count[bank][column] <= write_count[bank][column] + 1'b1;
                    end
                    if (metadata_write) begin
                        if (int'(chunk_index[CORE]) >= MAX_BAND_HEIGHT || chunk_index[CORE] >= slice_height ||
                            int'(chunk_size[CORE]) > MAX_CHUNK_BYTES) storage_fault[bank][column] <= 1'b1;
                        else begin
                            if (seen_chunks[int'(chunk_index[CORE])]) storage_fault[bank][column] <= 1'b1;
                            seen_chunks[int'(chunk_index[CORE])] <= 1'b1;
                            chunks[int'(chunk_index[CORE])] <= chunk_size[CORE];
                            chunk_count[bank][column] <= chunk_count[bank][column] + 1'b1;
                            chunk_sum[bank][column] <= chunk_sum[bank][column] + 32'(chunk_size[CORE]);
                        end
                    end
                end
            end
        end
    end

    always_ff @(posedge clk) begin
        if (!rst_n || clear) begin
            band_ready <= '0;
            bank_index <= '0;
            bank_y <= '0;
            read_bank <= 1'b0;
            next_index <= 0;
            read_row <= 0;
            read_column <= 0;
            payload_position <= '0;
            chunk_position <= 0;
            metadata_sent <= 1'b0;
            controller_fault <= 1'b0;
        end else begin
            if (begin_band) begin
                if (band_ready[begin_bank]) controller_fault <= 1'b1;
                bank_index[begin_bank] <= begin_index;
                bank_y[begin_bank] <= begin_y;
            end
            if (seal_band) begin
                if (band_ready[seal_bank]) controller_fault <= 1'b1;
                for (int column = 0; column < 4; column++) begin
                    if (chunk_count[seal_bank][column] != slice_height ||
                        chunk_sum[seal_bank][column] != 32'(write_count[seal_bank][column]))
                        controller_fault <= 1'b1;
                end
                band_ready[seal_bank] <= 1'b1;
            end
            if (chunk_valid && chunk_ready) metadata_sent <= 1'b1;
            if (out_valid && out_ready) begin
                chunk_position <= chunk_position + 16'(take_bytes);
                payload_position[read_column] <= payload_position[read_column] + 32'(take_bytes);
            end
            if (advance_chunk) begin
                metadata_sent <= 1'b0;
                chunk_position <= 0;
                if (read_column == 3) begin
                    read_column <= 0;
                    if (read_row + 16'd1 == slice_height) begin
                        read_row <= 0;
                        payload_position <= '0;
                        next_index <= next_index + 1'b1;
                        read_bank <= !read_bank;
                        band_ready[read_bank] <= 1'b0;
                    end else read_row <= read_row + 1'b1;
                end else read_column <= read_column + 1'b1;
            end
        end
    end
endmodule
