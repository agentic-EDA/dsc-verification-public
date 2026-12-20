module dsce_substream_mux #(
    parameter int FIFO_WORDS = 256,
    parameter int SIZE_DEPTH = 256
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear,
    input  dsce_types_pkg::cfg_t cfg,
    input  logic [0:3][31:0] max_se_size,
    input  logic push_valid,
    output logic push_ready,
    input  logic [0:3][63:0] push_bits,
    input  logic [0:3][31:0] push_length,
    input  logic flush,
    output logic drained,
    output logic quiescent,
    output logic [31:0] completed_count,
    output logic out_valid,
    input  logic out_ready,
    output logic [63:0] out_data,
    output logic [3:0] out_bytes,
    output logic [31:0] byte_count,
    output logic fault
);
    import dsce_math_pkg::*;
    localparam int FIFO_BITS = FIFO_WORDS * 64;
    typedef enum logic [1:0] {WAIT_GROUP, CHECK_STREAM, SEND_WORD} phase_t;
    phase_t phase;
    logic [1:0] active_ssp;
    logic [31:0] accepted_groups, completed_groups;
    logic [31:0] bit_count [0:3], size_count [0:3], funnel_count [0:3];
    logic [63:0] next_word [0:3];
    logic [6:0] available_bits [0:3];
    logic [7:0] next_size [0:3];
    logic [3:0] bank_fault;
    logic [6:0] held_bits;
    logic [63:0] held_word;
    logic push, consume, consume_word, eligible, need_word;
    logic controller_fault;
    int num_ssps, delay_groups;

    always_comb begin
        num_ssps = cfg.native_422 != 0 ? 4 : 3;
        delay_groups = cfg.mux_word_size + 4 * cfg.bits_per_component + 1;
        push_ready = !flush && !fault;
        for (int c = 0; c < 4; c++) begin
            if (c < num_ssps) begin
                push_ready &= size_count[c] < SIZE_DEPTH &&
                              bit_count[c] + push_length[c] <= FIFO_BITS && push_length[c] <= 64;
            end
        end
        eligible = flush ? completed_groups < accepted_groups :
                   accepted_groups > 32'(delay_groups + 1) &&
                   completed_groups < accepted_groups - 32'(delay_groups + 1);
    end

    assign push = push_valid && push_ready;
    assign need_word = funnel_count[active_ssp] < max_se_size[active_ssp];
    assign out_valid = phase == SEND_WORD;
    assign out_data = held_word;
    assign out_bytes = 4'(cfg.mux_word_size / 8);
    assign consume_word = out_valid && out_ready;
    assign consume = consume_word || (phase == CHECK_STREAM && !need_word && size_count[active_ssp] != 0);
    assign drained = flush && phase == WAIT_GROUP && completed_groups == accepted_groups;
    assign quiescent = phase == WAIT_GROUP && !eligible;
    assign completed_count = completed_groups;
    assign fault = controller_fault || |bank_fault;

    for (genvar c = 0; c < 4; c++) begin : stream_banks
        logic [63:0] balance [0:FIFO_WORDS-1];
        logic [7:0] sizes [0:SIZE_DEPTH-1];
        int unsigned write_pointer, read_pointer, size_write, size_read;
        int write_word, following_word, offset_bits, first_count, second_count;
        logic [63:0] first_mask, second_mask, first_value, second_value;
        logic [127:0] read_pair;
        logic bank_push, bank_consume, bank_word;

        assign bank_push = push && c < num_ssps;
        assign bank_consume = consume && active_ssp == 2'(c);
        assign bank_word = consume_word && active_ssp == 2'(c);
        assign next_size[c] = sizes[size_read];

        always_comb begin
            write_word = int'(write_pointer) / 64;
            following_word = (write_word + 1) % FIFO_WORDS;
            offset_bits = int'(write_pointer) % 64;
            first_count = imin(int'(push_length[c]), 64 - offset_bits);
            second_count = int'(push_length[c]) - first_count;
            first_mask = first_count == 64 ? '1 : (64'd1 << first_count) - 1;
            second_mask = second_count == 64 ? '1 : (64'd1 << second_count) - 1;
            first_value = (push_bits[c] >> second_count) & first_mask;
            second_value = push_bits[c] & second_mask;
            first_mask <<= 64 - offset_bits - first_count;
            first_value <<= 64 - offset_bits - first_count;
            second_mask <<= 64 - second_count;
            second_value <<= 64 - second_count;
            available_bits[c] = 7'(imin(int'(bit_count[c]), cfg.mux_word_size));
            read_pair = {balance[read_pointer/64], balance[(read_pointer/64+1)%FIFO_WORDS]};
            read_pair <<= read_pointer % 64;
            next_word[c] = available_bits[c] == 0 ? 64'd0 :
                           read_pair[127:64] & (64'hffffffffffffffff << (64-int'(available_bits[c])));
        end

        always_ff @(posedge clk) begin
            if (!rst_n || clear) begin
                write_pointer <= 0;
                read_pointer <= 0;
                size_write <= 0;
                size_read <= 0;
                bit_count[c] <= 0;
                size_count[c] <= 0;
                funnel_count[c] <= 0;
                bank_fault[c] <= 1'b0;
            end else begin
                bit_count[c] <= bit_count[c] + (bank_push ? push_length[c] : 32'd0) -
                                (bank_word ? 32'(held_bits) : 32'd0);
                size_count[c] <= size_count[c] + 32'(bank_push) - 32'(bank_consume);
                if (push_valid && c < num_ssps && push_length[c] > 64) bank_fault[c] <= 1'b1;
                if (bank_push) begin
                    if (first_count > 0)
                        balance[write_word] <= (balance[write_word] & ~first_mask) | first_value;
                    if (second_count > 0)
                        balance[following_word] <= (balance[following_word] & ~second_mask) | second_value;
                    write_pointer <= (write_pointer + push_length[c]) % FIFO_BITS;
                    sizes[size_write] <= 8'(push_length[c]);
                    size_write <= (size_write + 1) % SIZE_DEPTH;
                end
                if (bank_word) read_pointer <= (read_pointer + 32'(held_bits)) % FIFO_BITS;
                if (bank_consume) begin
                    if (size_count[c] == 0 || funnel_count[c] + (bank_word ? 32'(cfg.mux_word_size) : 32'd0) < 32'(next_size[c]))
                        bank_fault[c] <= 1'b1;
                    funnel_count[c] <= funnel_count[c] + (bank_word ? 32'(cfg.mux_word_size) : 32'd0) - 32'(next_size[c]);
                    size_read <= (size_read + 1) % SIZE_DEPTH;
                end
            end
        end
    end

    always_ff @(posedge clk) begin
        if (!rst_n || clear) begin
            phase <= WAIT_GROUP;
            active_ssp <= '0;
            accepted_groups <= '0;
            completed_groups <= '0;
            byte_count <= '0;
            held_bits <= '0;
            held_word <= '0;
            controller_fault <= 1'b0;
        end else begin
            if (push) accepted_groups <= accepted_groups + 1'b1;
            case (phase)
                WAIT_GROUP: if (eligible) begin
                    active_ssp <= '0;
                    phase <= CHECK_STREAM;
                end
                CHECK_STREAM: begin
                    if (size_count[active_ssp] == 0) controller_fault <= 1'b1;
                    else if (need_word) begin
                        held_word <= next_word[active_ssp];
                        held_bits <= available_bits[active_ssp];
                        phase <= SEND_WORD;
                    end
                end
                SEND_WORD: begin end
                default: controller_fault <= 1'b1;
            endcase
            if (consume) begin
                if (consume_word) byte_count <= byte_count + 32'(cfg.mux_word_size / 8);
                if (int'(active_ssp) + 1 == num_ssps) begin
                    completed_groups <= completed_groups + 1'b1;
                    phase <= WAIT_GROUP;
                end else begin
                    active_ssp <= active_ssp + 1'b1;
                    phase <= CHECK_STREAM;
                end
            end
        end
    end
endmodule
