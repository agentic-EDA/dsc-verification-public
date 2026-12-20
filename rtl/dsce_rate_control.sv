module dsce_rate_control (
    input  logic enable,
    input  logic [1:0] operation, // 0: scale/offset, 1: group RC, 2: one drain event
    input  dsce_types_pkg::cfg_t cfg,
    input  dsce_types_pkg::work_t request,
    output dsce_types_pkg::work_t result
);
    import dsce_types_pkg::*;
    import dsce_math_pkg::*;

    function automatic state_t remove_pixel(input cfg_t cfg, input state_t previous);
        state_t s;
        int removed, adjustment, bytes_in_chunk;
        s = previous;
        s.bpgFracAccum += cfg.bits_per_pixel & 15;
        removed = (cfg.bits_per_pixel >>> 4) + (s.bpgFracAccum >>> 4);
        s.bufferFullness -= removed;
        s.numBitsChunk += removed;
        s.bpgFracAccum &= 15;
        s.chunkPixelTimes++;
        if (s.chunkPixelTimes >= s.sliceWidth) begin
            if (cfg.vbr_enable != 0) begin
                bytes_in_chunk = (s.numBitsChunk-s.bitsClamped+7)/8;
                adjustment = bytes_in_chunk*8-(s.numBitsChunk-s.bitsClamped);
                s.bitsClamped = 0;
                s.last_chunk_size = bytes_in_chunk;
            end else begin
                adjustment = cfg.chunk_size*8-s.numBitsChunk;
                s.last_chunk_size = cfg.chunk_size;
            end
            s.bufferFullness -= adjustment;
            s.bpgFracAccum = 0;
            s.numBitsChunk = 0;
            s.chunkCount++;
            s.chunkPixelTimes = 0;
        end
        return s;
    endfunction

    always_comb begin : rate_datapath
        int target, increment, pixels, previous_qp, previous2_qp, estimated, old_estimated;
        int transformed, range_index, delayed_range, minimum_qp, maximum_qp, low_target, high_target;
        int qp, current_qp, qp_increment, mpp_count, activity, save_threshold, throttle;
        logic overflow_avoid;
        result = request;
        target = 0;
        increment = 0;
        pixels = 0;
        previous_qp = request.s.stQp;
        previous2_qp = request.s.prevQp;
        estimated = 0;
        old_estimated = request.s.rcSizeGroup;
        transformed = 0;
        range_index = 0;
        delayed_range = 0;
        minimum_qp = 0;
        maximum_qp = 0;
        low_target = 0;
        high_target = 0;
        qp = 0;
        current_qp = 0;
        qp_increment = 0;
        mpp_count = 0;
        activity = 0;
        save_threshold = 0;
        throttle = 0;
        overflow_avoid = 1'b0;
        if (enable && operation == 0) begin
            if (request.s.groupCount == 0) begin
                result.s.currentScale = cfg.initial_scale_value;
                result.s.scaleAdjustCounter = 1;
            end else if (request.y == 0 && request.s.currentScale > 8) begin
                result.s.scaleAdjustCounter++;
                if (result.s.scaleAdjustCounter >= cfg.scale_decrement_interval) begin
                    result.s.scaleAdjustCounter = 0;
                    result.s.currentScale--;
                end
            end else if (request.s.scaleIncrementStart != 0) begin
                result.s.scaleAdjustCounter++;
                if (result.s.scaleAdjustCounter >= cfg.scale_increment_interval) begin
                    result.s.scaleAdjustCounter = 0;
                    result.s.currentScale++;
                end
            end
            target = request.y == 0 ? cfg.first_line_bpg_ofs : -(cfg.nfl_bpg_offset >>> 11);
            increment = request.y == 0 ? -(cfg.first_line_bpg_ofs << 11) : cfg.nfl_bpg_offset;
            if (request.y == 1) begin
                target += cfg.second_line_bpg_ofs;
                increment -= cfg.second_line_bpg_ofs << 11;
                if (request.s.secondOffsetApplied == 0) begin
                    result.s.secondOffsetApplied = 1;
                    result.s.rcXformOffset -= cfg.second_line_ofs_adj;
                end
            end else begin
                target -= cfg.nsl_bpg_offset >>> 11;
                increment += cfg.nsl_bpg_offset;
            end
            if (request.s.pixelCount < cfg.initial_xmit_delay) begin
                pixels = request.s.pixelCount == 0 ? 3 : request.s.pixelCount-request.s.prevPixelCount;
                pixels = imin(cfg.initial_xmit_delay-request.s.pixelCount, pixels);
                increment -= (cfg.bits_per_pixel*pixels) << 7;
            end else if (cfg.scale_increment_interval != 0 && request.s.scaleIncrementStart == 0 && request.y > 0 && result.s.rcXformOffset > 0) begin
                result.s.currentScale = 9;
                result.s.scaleAdjustCounter = 0;
                result.s.scaleIncrementStart = 1;
            end
            result.s.prevPixelCount = request.s.pixelCount;
            target -= cfg.slice_bpg_offset >>> 11;
            increment += cfg.slice_bpg_offset;
            result.s.throttleFrac += increment;
            result.s.rcXformOffset += result.s.throttleFrac >>> 11;
            result.s.throttleFrac &= 2047;
            if (result.s.rcXformOffset < cfg.final_offset) result.s.rcOffsetClampEnable = 1;
            if (result.s.rcOffsetClampEnable != 0) result.s.rcXformOffset = imin(result.s.rcXformOffset, cfg.final_offset);
            result.scale = result.s.currentScale;
            result.bpg_offset = target;
        end else if (enable && operation == 2) begin
            result.s = remove_pixel(cfg, result.s);
        end else if (enable) begin
            for (int i = 0; i < 3; i++) begin
                if (i < request.valid_samples) begin
                    result.s.pixelCount++;
                    if (result.s.pixelCount >= cfg.initial_xmit_delay) result.s = remove_pixel(cfg, result.s);
                end
            end
            for (int u = 0; u < 4; u++) begin
                if (u < request.s.unitsPerGroup) estimated += sx(request.s.rcSizeUnit[u]);
                mpp_count += sx(request.s.midpointSelected[u]);
            end
            throttle = request.s.rcXformOffset-cfg.rc_model_size;
            transformed = (request.scale*(result.s.bufferFullness+throttle)) >>> 3;
            overflow_avoid = result.s.bufferFullness+throttle > (cfg.native_422 != 0 ? -224 : -172);
            for (int i = 1; i < 15; i++) begin
                if (transformed > sx(cfg.rc_buf_thresh[i-1])-cfg.rc_model_size) range_index = i;
            end
            if (transformed > 0) result.s.errorOccurred = 1;
            delayed_range = request.s.prevRange;
            result.s.prevRange = range_index;
            target = imax(0, ((cfg.bits_per_pixel*request.valid_samples+8) >>> 4) +
                          cfg.rc_range_parameters[delayed_range].range_bpg_offset + request.bpg_offset);
            minimum_qp = cfg.rc_range_parameters[delayed_range].range_min_qp;
            maximum_qp = cfg.rc_range_parameters[delayed_range].range_max_qp;
            low_target = imax(0, target-cfg.rc_tgt_offset_lo);
            high_target = imax(0, target+cfg.rc_tgt_offset_hi);
            qp_increment = (request.s.codedGroupSize-target) >>> 1;
            if (cfg.native_420 != 0)
                activity = request.s.prevQp + imax(sx(request.s.predictedSize[0]), sx(request.s.predictedSize[1])) + sx(request.s.predictedSize[2]);
            else if (cfg.native_422 == 0)
                activity = request.s.prevQp + sx(request.s.predictedSize[0]) + imax(sx(request.s.predictedSize[1]), sx(request.s.predictedSize[2]));
            else
                activity = request.s.prevQp + ((sx(request.s.predictedSize[0])+sx(request.s.predictedSize[3])+sx(request.s.predictedSize[1])+sx(request.s.predictedSize[2])) >>> 1);
            save_threshold = sx(request.s.cpntBitDepth[0])+sx(request.s.cpntBitDepth[1])-2;
            if (request.y > 0 && request.s.firstFlat == -1) begin
                if (request.s.ichSelected == 0 && mpp_count >= 3) begin
                    result.s.mppState++;
                    if (result.s.mppState >= 2) result.s.bitSaveMode = 2;
                end else if (request.s.ichSelected == 0 && activity >= save_threshold) begin
                    result.s.bitSaveMode = request.s.bitSaveMode;
                end else if (request.s.ichSelected != 0) begin
                    result.s.bitSaveMode = imax(1, request.s.bitSaveMode);
                end else begin
                    result.s.mppState = 0;
                    result.s.bitSaveMode = 0;
                end
            end else begin
                result.s.mppState = 0;
                result.s.bitSaveMode = 0;
            end
            qp = previous_qp;
            if (result.s.bufferFullness < 192) qp = minimum_qp;
            else if (result.s.bitSaveMode != 0) begin
                maximum_qp = imin(cfg.bits_per_component*2-1, maximum_qp+1);
                qp = result.s.bitSaveMode == 1 ? previous_qp : previous_qp+2;
            end else if (estimated == request.s.unitsPerGroup) begin
                minimum_qp = imax(minimum_qp-4, 0);
                qp = previous_qp-1;
            end else if (estimated < low_target) begin
                qp = previous_qp-1;
            end else if (result.s.bufferFullness >= 64 && request.s.codedGroupSize > high_target) begin
                current_qp = imax(previous_qp, minimum_qp);
                qp = current_qp;
                if (previous2_qp == current_qp) begin
                    if (estimated*2 < old_estimated*cfg.rc_edge_factor) qp += qp_increment;
                end else if (previous2_qp < current_qp) begin
                    if (estimated*2 < old_estimated*cfg.rc_edge_factor && current_qp < cfg.rc_quant_incr_limit0) qp += qp_increment;
                end else if (current_qp < cfg.rc_quant_incr_limit1) begin
                    qp += qp_increment;
                end
            end
            qp = clamp(qp, minimum_qp, maximum_qp);
            if (overflow_avoid) qp = cfg.rc_range_parameters[14].range_max_qp;
            result.s.rcSizeGroup = estimated;
            result.s.stQp = qp;
            result.s.prevQp = previous_qp;
            if (result.s.bufferFullness > cfg.rcb_bits) result.s.errorOccurred = 1;
            // The reference applies this after the complete group RC call.
            if (result.s.bufferFullness < 0) begin
                if (cfg.vbr_enable != 0) begin
                    result.s.bitsClamped -= result.s.bufferFullness;
                    result.s.bufferFullness = 0;
                end else result.s.errorOccurred = 1;
            end
        end
    end
endmodule
