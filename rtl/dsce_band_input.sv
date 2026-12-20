module dsce_band_input #(
    parameter int MAX_FRAME_WIDTH = 1920,
    parameter int MAX_BAND_HEIGHT = 24
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear,
    input  logic [15:0] frame_width,
    input  logic [15:0] frame_height,
    input  logic [15:0] band_height,
    input  logic in_valid,
    output logic in_ready,
    input  logic [63:0] in_data,
    output logic [1:0] band_full,
    output logic [0:1][15:0] band_index,
    output logic [0:1][15:0] band_y,
    input  logic release_valid,
    input  logic release_bank,
    input  logic [1:0] read_valid,
    input  logic [1:0] read_bank,
    input  logic [0:1][15:0] read_address,
    output logic [0:1][63:0] read_data
);
    localparam int DEPTH = MAX_FRAME_WIDTH * MAX_BAND_HEIGHT;
    logic write_bank;
    logic [15:0] write_address, x, rows_written, row_in_band, next_band;
    logic [0:1][0:1][63:0] bank_reads;
    logic push;
    assign in_ready = rows_written < frame_height && !band_full[write_bank];
    assign push = in_valid && in_ready;

    for (genvar bank = 0; bank < 2; bank++) begin : input_banks
        logic [63:0] memory [0:DEPTH-1];
        always_ff @(posedge clk) begin
            if (rst_n && !clear && push && write_bank == 1'(bank)) memory[int'(write_address)] <= in_data;
        end
        for (genvar port_index = 0; port_index < 2; port_index++) begin : readers
            assign bank_reads[bank][port_index] = read_valid[port_index] && band_full[bank] &&
                int'(read_address[port_index]) < DEPTH ? memory[int'(read_address[port_index])] : 64'd0;
        end
    end
    for (genvar port_index = 0; port_index < 2; port_index++) begin : select_read_bank
        assign read_data[port_index] = bank_reads[read_bank[port_index]][port_index];
    end

    always_ff @(posedge clk) begin
        if (!rst_n || clear) begin
            band_full <= '0;
            band_index <= '0;
            band_y <= '0;
            write_bank <= 1'b0;
            write_address <= 0;
            x <= 0;
            rows_written <= 0;
            row_in_band <= 0;
            next_band <= 0;
        end else begin
            if (release_valid) band_full[release_bank] <= 1'b0;
            if (push) begin
                write_address <= write_address + 1'b1;
                if (x + 16'd1 == frame_width) begin
                    x <= 0;
                    rows_written <= rows_written + 1'b1;
                    if (row_in_band + 16'd1 == band_height) begin
                        band_full[write_bank] <= 1'b1;
                        band_index[write_bank] <= next_band;
                        band_y[write_bank] <= rows_written + 16'd1 - band_height;
                        write_bank <= !write_bank;
                        write_address <= 0;
                        row_in_band <= 0;
                        next_band <= next_band + 1'b1;
                    end else row_in_band <= row_in_band + 1'b1;
                end else x <= x + 1'b1;
            end
        end
    end
endmodule
