module dsce_output_buffer #(
    parameter int CAPACITY = 4096,
    parameter int MAX_HEIGHT = 256
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear,
    input  logic in_valid,
    output logic in_ready,
    input  logic [63:0] in_data,
    input  logic [3:0] in_bytes,
    input  logic chunk_write,
    input  logic [15:0] chunk_index,
    input  logic [15:0] chunk_size,
    input  logic seal,
    input  logic [31:0] seal_bytes,
    input  logic [15:0] seal_chunks,
    input  logic vbr,
    input  logic [15:0] cbr_chunk_size,
    output logic out_valid,
    input  logic out_ready,
    output logic [7:0] out_data,
    output logic chunk_valid,
    input  logic chunk_ready,
    output logic [15:0] chunk_data,
    output logic drained,
    output logic fault,
    output logic [31:0] written_bytes,
    output logic [31:0] high_watermark
);
    localparam int BANK_DEPTH = CAPACITY / 8;
    logic [15:0] chunk_memory [0:MAX_HEIGHT-1];
    logic [MAX_HEIGHT-1:0] chunk_written;
    logic [31:0] write_count, read_count, output_length, chunk_read;
    logic [15:0] chunks;
    logic [31:0] occupancy, next_occupancy;
    logic [0:7][7:0] bank_read;
    logic sealed, push, pop;

    assign occupancy = write_count >= read_count ? write_count - read_count : 32'd0;
    assign in_ready = !sealed && in_bytes >= 1 && in_bytes <= 8 && occupancy + 32'(in_bytes) <= CAPACITY;
    assign push = in_valid && in_ready;
    assign out_valid = read_count < write_count || (sealed && read_count < output_length);
    assign out_data = read_count < write_count ? bank_read[read_count%8] : 8'd0;
    assign pop = out_valid && out_ready;
    assign written_bytes = write_count;
    assign next_occupancy = occupancy + (push ? 32'(in_bytes) : 32'd0) - 32'(pop && read_count < write_count);
    assign chunk_valid = sealed && chunk_read < 32'(chunks);
    assign chunk_data = vbr ? (chunk_valid ? chunk_memory[chunk_read] : 16'd0) : cbr_chunk_size;
    assign drained = sealed && read_count == output_length && chunk_read == 32'(chunks);

    for (genvar bank = 0; bank < 8; bank++) begin : byte_banks
        logic [7:0] memory [0:BANK_DEPTH-1];
        int offset_bytes;
        always_comb offset_bytes = (bank + 8 - int'(write_count%8)) % 8;
        assign bank_read[bank] = memory[(read_count%CAPACITY)/8];
        always_ff @(posedge clk) begin
            if (rst_n && !clear && push && offset_bytes < int'(in_bytes))
                memory[((write_count+32'(offset_bytes))%CAPACITY)/8] <= in_data[63-offset_bytes*8 -: 8];
        end
    end

    always_ff @(posedge clk) begin
        if (!rst_n || clear) begin
            write_count <= 0;
            read_count <= 0;
            output_length <= 0;
            chunks <= 0;
            chunk_read <= 0;
            chunk_written <= '0;
            high_watermark <= 0;
            sealed <= 1'b0;
            fault <= 1'b0;
        end else begin
            if (next_occupancy > high_watermark) high_watermark <= next_occupancy;
            if (push) write_count <= write_count + 32'(in_bytes);
            if (pop) read_count <= read_count + 1'b1;
            if (in_valid && (in_bytes == 0 || in_bytes > 8)) fault <= 1'b1;
            if (chunk_write) begin
                if (int'(chunk_index) < MAX_HEIGHT) begin
                    chunk_memory[int'(chunk_index)] <= chunk_size;
                    chunk_written[int'(chunk_index)] <= 1'b1;
                end else fault <= 1'b1;
            end
            if (seal) begin
                if (seal_bytes < write_count || int'(seal_chunks) > MAX_HEIGHT || push || sealed)
                    fault <= 1'b1;
                else begin
                    output_length <= seal_bytes;
                    chunks <= seal_chunks;
                    sealed <= 1'b1;
                end
                for (int i = 0; i < MAX_HEIGHT; i++) begin
                    if (vbr && i < int'(seal_chunks) && !chunk_written[i] &&
                        !(chunk_write && int'(chunk_index) == i)) fault <= 1'b1;
                end
            end
            if (chunk_valid && chunk_ready) chunk_read <= chunk_read + 1'b1;
        end
    end
endmodule
