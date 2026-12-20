module dsce_bp_search #(
    parameter int MAX_WIDTH = 512
) (
    input  logic clk,
    input  logic rst_n,
    input  logic clear,
    input  logic clear_line,
    input  logic enable,
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    input  logic [15:0] read_group,
    output logic [3:0] prediction,
    output logic prediction_valid,
    output dsce_types_pkg::work_t result
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;
    localparam int GROUPS = (MAX_WIDTH + 2) / 3;
    logic [3:0] decisions [0:GROUPS-1];
    logic [GROUPS-1:0] valid_decisions;
    logic update;
    logic [3:0] selected;

    always_comb begin : parallel_components
        int last_component, difference, predicted, cost, subcost, minimum, best;
        int costs [0:12];
        last_component = cfg.native_420 != 0 ? 1 : request.s.numComponents - 1;
        difference = 0;
        predicted = 0;
        cost = 0;
        subcost = 0;
        minimum = 0;
        best = 0;
        result = request;
        selected = '0;
        update = 1'b0;
        for (int v = 0; v < 13; v++) costs[v] = 0;
        if (enable) begin
            if (request.x == 0) begin
                result.s.bpCount = 0;
                result.s.lastEdgeCount = 10;
                result.s.lastErr = '0;
            end
            result.s.edgeDetected = 0;
            for (int c = 0; c < 4; c++) begin
                if (c <= last_component) begin
                    difference = prev_at(request, c, request.x) -
                                 (request.x > 0 ? prev_at(request, c, request.x - 1) :
                                  1 << (sx(request.s.cpntBitDepth[c]) - 1));
                    if (iabs(difference) > (32 << (cfg.bits_per_component - 8)))
                        result.s.edgeDetected = 1;
                    for (int v = 0; v < 13; v++) begin
                        if (request.x % 3 == 0) result.s.predErr[c][v] = 0;
                        predicted = request.x > v ? prev_at(request, c, request.x - 1 - v) :
                                    1 << (sx(request.s.cpntBitDepth[c]) - 1);
                        difference = iabs(prev_at(request, c, request.x) - predicted);
                        result.s.predErr[c][v] = sx(result.s.predErr[c][v]) +
                            imin(difference >>> (sx(request.s.cpntBitDepth[c]) - 7), 63);
                        if (request.x % 3 == 2)
                            result.s.lastErr[c][(request.x / 3) % 3][v] = result.s.predErr[c][v];
                    end
                end
            end
            result.s.lastEdgeCount = result.s.edgeDetected != 0 ? 0 : result.s.lastEdgeCount + 1;
            result.m.pred_sel = int'(decisions[request.x/3]);
            if (request.x % 3 == 2) begin
                for (int v = 0; v < 13; v++) begin
                    cost = 0;
                    for (int b = 0; b < 3; b++) begin
                        subcost = 0;
                        for (int c = 0; c < 4; c++)
                            if (c < request.s.numComponents) subcost += sx(result.s.lastErr[c][b][v]);
                        cost += imin(511, subcost);
                    end
                    costs[v] = cost >>> 3;
                end
                minimum = costs[0];
                for (int v = 2; v <= 9; v++) begin
                    if (minimum > costs[v]) begin
                        minimum = costs[v];
                        best = v + 2;
                    end
                end
                if (cfg.block_pred_enable != 0 && request.x >= 9)
                    result.s.bpCount = best > 2 ? result.s.bpCount + 1 : 0;
                selected = result.s.bpCount >= 3 && result.s.lastEdgeCount < 3 ? 4'(best) : 4'd0;
                update = 1'b1;
                result.m.pred_sel = int'(selected);
            end
        end
    end

    assign prediction = int'(read_group) < GROUPS ? decisions[int'(read_group)] : 4'd0;
    assign prediction_valid = int'(read_group) < GROUPS && valid_decisions[int'(read_group)];

    always_ff @(posedge clk) begin
        if (!rst_n || clear) begin
            valid_decisions <= '0;
            for (int i = 0; i < GROUPS; i++) decisions[i] <= '0;
        end else if (clear_line) begin
            valid_decisions <= '0;
        end else if (enable) begin
            if (update) decisions[request.x/3] <= selected;
            if (update || request.x + 1 == request.s.sliceWidth)
                valid_decisions[request.x/3] <= 1'b1;
        end
    end
endmodule
