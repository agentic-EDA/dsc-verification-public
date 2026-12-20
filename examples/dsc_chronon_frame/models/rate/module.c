#include "pqr_bindings.h"
#include "slang_abi.h"

static int dsc_imin(int a, int b) { return a < b ? a : b; }
static int dsc_imax(int a, int b) { return a > b ? a : b; }
static int dsc_clamp(int v, int lo, int hi) { return v > hi ? hi : (v < lo ? lo : v); }

static state_t dsc_remove_pixel(const cfg_t* cfg, const state_t* previous) {
    state_t s = *previous;
    int removed;
    int adjustment;
    int bytes_in_chunk;

    s.bpgFracAccum += (cfg->bits_per_pixel & 15);
    removed = (cfg->bits_per_pixel >> 4) + (s.bpgFracAccum >> 4);
    s.bufferFullness -= removed;
    s.numBitsChunk += removed;
    s.bpgFracAccum &= 15;
    s.chunkPixelTimes++;

    if (s.chunkPixelTimes >= s.sliceWidth) {
        if (cfg->vbr_enable != 0) {
            uint32_t nbc = (uint32_t)s.numBitsChunk;
            uint32_t bc = (uint32_t)s.bitsClamped;
            bytes_in_chunk = (int)((nbc - bc + 7u) / 8u);
            adjustment = bytes_in_chunk * 8 - (s.numBitsChunk - s.bitsClamped);
            s.bitsClamped = 0;
            s.last_chunk_size = bytes_in_chunk;
        } else {
            adjustment = cfg->chunk_size * 8 - s.numBitsChunk;
            s.last_chunk_size = cfg->chunk_size;
        }
        s.bufferFullness -= adjustment;
        s.bpgFracAccum = 0;
        s.numBitsChunk = 0;
        s.chunkCount++;
        s.chunkPixelTimes = 0;
    }
    return s;
}

void dsce_subc_rate(unsigned operation, const cfg_t* cfg, const work_t* request, work_t* out) {
    work_t result = *request;

    if (operation == 0u) {
        int target;
        int increment;
        int rcx = result.s.rcXformOffset;
        const int unity_scale = (1 << 3);

        if (request->s.groupCount == 0) {
            result.s.currentScale = cfg->initial_scale_value;
            result.s.scaleAdjustCounter = 1;
        } else if ((request->y == 0) && (request->s.currentScale > unity_scale)) {
            result.s.scaleAdjustCounter++;
            if (result.s.scaleAdjustCounter >= cfg->scale_decrement_interval) {
                result.s.scaleAdjustCounter = 0;
                result.s.currentScale--;
            }
        } else if (request->s.scaleIncrementStart != 0) {
            result.s.scaleAdjustCounter++;
            if (result.s.scaleAdjustCounter >= cfg->scale_increment_interval) {
                result.s.scaleAdjustCounter = 0;
                result.s.currentScale++;
            }
        }

        if (request->y == 0) {
            target = cfg->first_line_bpg_ofs;
            increment = -(cfg->first_line_bpg_ofs << 11);
        } else {
            target = -(cfg->nfl_bpg_offset >> 11);
            increment = cfg->nfl_bpg_offset;
        }

        if (request->y == 1) {
            target += cfg->second_line_bpg_ofs;
            increment -= (cfg->second_line_bpg_ofs << 11);
            if (request->s.secondOffsetApplied == 0) {
                result.s.secondOffsetApplied = 1;
                rcx -= cfg->second_line_ofs_adj;
                result.s.rcXformOffset = rcx;
            }
        } else {
            target -= (cfg->nsl_bpg_offset >> 11);
            increment += cfg->nsl_bpg_offset;
        }

        if (request->s.pixelCount < cfg->initial_xmit_delay) {
            int pixels;
            if (request->s.pixelCount == 0)
                pixels = 3;
            else
                pixels = request->s.pixelCount - request->s.prevPixelCount;
            pixels = dsc_imin(cfg->initial_xmit_delay - request->s.pixelCount, pixels);
            increment -= (cfg->bits_per_pixel * pixels) << 7;
        } else {
            if (cfg->scale_increment_interval != 0 && request->s.scaleIncrementStart == 0 &&
                request->y > 0 && result.s.rcXformOffset > 0) {
                result.s.currentScale = 9;
                result.s.scaleAdjustCounter = 0;
                result.s.scaleIncrementStart = 1;
            }
        }

        result.s.prevPixelCount = request->s.pixelCount;

        target -= (cfg->slice_bpg_offset >> 11);
        increment += cfg->slice_bpg_offset;

        result.s.throttleFrac += increment;
        result.s.rcXformOffset = result.s.rcXformOffset + (result.s.throttleFrac >> 11);
        result.s.throttleFrac &= 2047;

        if (result.s.rcXformOffset < cfg->final_offset)
            result.s.rcOffsetClampEnable = 1;

        if (result.s.rcOffsetClampEnable != 0)
            result.s.rcXformOffset = dsc_imin(result.s.rcXformOffset, cfg->final_offset);

        result.scale = result.s.currentScale;
        result.bpg_offset = target;
    } else if (operation == 1u) {
        int estimated = 0;
        int mpp_count = 0;
        int i;
        int throttle;
        int transformed;
        int overflow_avoid;
        int range_index = 0;
        int delayed_range;
        int target;
        int minimum_qp;
        int maximum_qp;
        int low_target;
        int high_target;
        int qp_increment;
        int activity;
        int save_threshold;
        int qp;
        int previous_qp = request->s.stQp;
        int previous2_qp = request->s.prevQp;
        int old_estimated = request->s.rcSizeGroup;

        for (i = 0; i < 3; ++i) {
            if (i < request->valid_samples) {
                result.s.pixelCount++;
                if (result.s.pixelCount >= cfg->initial_xmit_delay)
                    result.s = dsc_remove_pixel(cfg, &result.s);
            }
        }

        for (i = 0; i < 4; ++i) {
            if (i < request->s.unitsPerGroup)
                estimated += request->s.rcSizeUnit[i];
            mpp_count += request->s.midpointSelected[i];
        }

        throttle = request->s.rcXformOffset - cfg->rc_model_size;
        transformed = (request->scale * (result.s.bufferFullness + throttle)) >> 3;

        overflow_avoid = (result.s.bufferFullness + throttle) >
            (cfg->native_422 != 0 ? -224 : -172);

        for (i = 0; i < 15; ++i) {
            if (transformed > (cfg->rc_buf_thresh[i > 0 ? i - 1 : 0] - cfg->rc_model_size))
                range_index = i;
        }

        if (transformed > 0)
            result.s.errorOccurred = 1;

        delayed_range = request->s.prevRange;
        result.s.prevRange = range_index;

        target = dsc_imax(0,
            (((cfg->bits_per_pixel * request->valid_samples) + 8) >> 4)
            + cfg->rc_range_parameters[delayed_range].range_bpg_offset + request->bpg_offset);
        minimum_qp = cfg->rc_range_parameters[delayed_range].range_min_qp;
        maximum_qp = cfg->rc_range_parameters[delayed_range].range_max_qp;

        low_target = dsc_imax(0, target - cfg->rc_tgt_offset_lo);
        high_target = dsc_imax(0, target + cfg->rc_tgt_offset_hi);
        qp_increment = (request->s.codedGroupSize - target) >> 1;

        if (cfg->native_420 != 0) {
            activity = request->s.prevQp
                + dsc_imax(request->s.predictedSize[0], request->s.predictedSize[1])
                + request->s.predictedSize[2];
        } else if (cfg->native_422 == 0) {
            activity = request->s.prevQp + request->s.predictedSize[0]
                + dsc_imax(request->s.predictedSize[1], request->s.predictedSize[2]);
        } else {
            activity = request->s.prevQp +
                ((request->s.predictedSize[0] + request->s.predictedSize[3]
                  + request->s.predictedSize[1] + request->s.predictedSize[2]) >> 1);
        }

        save_threshold = request->s.cpntBitDepth[0] + request->s.cpntBitDepth[1] - 2;

        if (request->y > 0 && request->s.firstFlat == -1) {
            if (request->s.ichSelected == 0 && mpp_count >= 3) {
                result.s.mppState++;
                if (result.s.mppState >= 2)
                    result.s.bitSaveMode = 2;
            } else if (request->s.ichSelected == 0 && activity >= save_threshold) {
                result.s.bitSaveMode = request->s.bitSaveMode;
            } else if (request->s.ichSelected != 0) {
                result.s.bitSaveMode = dsc_imax(1, request->s.bitSaveMode);
            } else {
                result.s.mppState = 0;
                result.s.bitSaveMode = 0;
            }
        } else {
            result.s.mppState = 0;
            result.s.bitSaveMode = 0;
        }

        qp = previous_qp;
        if (result.s.bufferFullness < 192) {
            qp = minimum_qp;
        } else if (result.s.bitSaveMode != 0) {
            maximum_qp = dsc_imin(cfg->bits_per_component * 2 - 1, maximum_qp + 1);
            if (result.s.bitSaveMode == 1)
                qp = previous_qp;
            else
                qp = previous_qp + 2;
        } else if (estimated == request->s.unitsPerGroup) {
            minimum_qp = dsc_imax(minimum_qp - 4, 0);
            qp = previous_qp - 1;
        } else if (estimated < low_target) {
            qp = previous_qp - 1;
        } else if (result.s.bufferFullness >= 64 && request->s.codedGroupSize > high_target) {
            int current_qp = dsc_imax(previous_qp, minimum_qp);
            qp = current_qp;
            if (previous2_qp == current_qp) {
                if ((estimated * 2) < (old_estimated * cfg->rc_edge_factor))
                    qp = qp + qp_increment;
            } else if (previous2_qp < current_qp) {
                if (((estimated * 2) < (old_estimated * cfg->rc_edge_factor)) &&
                    (current_qp < cfg->rc_quant_incr_limit0))
                    qp = qp + qp_increment;
            } else if (current_qp < cfg->rc_quant_incr_limit1) {
                qp = qp + qp_increment;
            }
        }

        qp = dsc_clamp(qp, minimum_qp, maximum_qp);

        if (overflow_avoid)
            qp = cfg->rc_range_parameters[14].range_max_qp;

        result.s.rcSizeGroup = estimated;
        result.s.stQp = qp;
        result.s.prevQp = previous_qp;

        if (result.s.bufferFullness > cfg->rcb_bits)
            result.s.errorOccurred = 1;

        if (result.s.bufferFullness < 0) {
            if (cfg->vbr_enable != 0) {
                result.s.bitsClamped -= result.s.bufferFullness;
                result.s.bufferFullness = 0;
            } else {
                result.s.errorOccurred = 1;
            }
        }
    } else if (operation == 2u) {
        result.s = dsc_remove_pixel(cfg, &result.s);
    }

    *out = result;
}
