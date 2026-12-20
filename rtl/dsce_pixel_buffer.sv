module dsce_pixel_buffer #(
    parameter int MAX_WIDTH = 512
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear_slice,
    input  logic release_line,
    input  logic [15:0] line_width,
    input  logic [15:0] slice_height,
    input  logic in_valid,
    output logic in_ready,
    input  logic [0:3][31:0] in_samples,
    input  int signed read_base,
    output logic [0:3][0:31][31:0] window_data,
    output logic line_full,
    output logic [15:0] line_index
);
    localparam int COUNT_BITS = MAX_WIDTH > 1 ? $clog2(MAX_WIDTH) : 1;
    logic [0:1][0:3][0:31][31:0] bank_windows;
    logic [1:0] full;
    logic write_bank, read_bank;
    logic [COUNT_BITS-1:0] fill;
    logic [15:0] written_rows;

    assign in_ready = written_rows < slice_height && !full[write_bank] &&
                      line_width != 0 && int'(line_width) <= MAX_WIDTH;
    assign line_full = full[read_bank];

    always_ff @(posedge clk) begin
        if (!rst_n || clear_slice) begin
            full <= '0;
            write_bank <= 1'b0;
            read_bank <= 1'b0;
            fill <= '0;
            written_rows <= '0;
            line_index <= '0;
        end else begin
            if (release_line && line_full) begin
                full[read_bank] <= 1'b0;
                read_bank <= !read_bank;
                line_index <= line_index + 1'b1;
            end
            if (in_valid && in_ready) begin
                if (int'(fill) + 1 == int'(line_width)) begin
                    full[write_bank] <= 1'b1;
                    write_bank <= !write_bank;
                    fill <= '0;
                    written_rows <= written_rows + 1'b1;
                end else begin
                    fill <= fill + 1'b1;
                end
            end
        end
    end

    assign window_data = bank_windows[read_bank];

    for (genvar bank = 0; bank < 2; bank++) begin : row_banks
        for (genvar channel = 0; channel < 4; channel++) begin : component_banks
            logic [15:0] memory [0:MAX_WIDTH-1];

            always_ff @(posedge clk) begin
                if (rst_n && !clear_slice && in_valid && in_ready && write_bank == 1'(bank))
                    memory[fill] <= in_samples[channel][15:0];
            end

            always_comb begin : read_window
                int address;
                address = 0;
                bank_windows[bank][channel] = '0;
                for (int i = 0; i < 32; i++) begin
                    address = read_base + i;
                    if (address >= int'(line_width)) address = int'(line_width) - 1;
                    if (line_full && address >= 0 && address < MAX_WIDTH)
                        bank_windows[bank][channel][i] = {16'd0, memory[address]};
                end
            end
        end
    end
endmodule
