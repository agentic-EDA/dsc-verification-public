/* Use the project's group encoder as the independent force-MPP oracle. */
#include "vdo.h"
#include "utl.h"
#include "slang_abi.h"
#include "dsce_entropy.h"
#include "project_qlevel_tables.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int unpack(const char *hex, void *output, size_t bytes) {
    if (strlen(hex) != 2 * bytes || bytes % 4)
        return 0;
    for (size_t i = 0; i < bytes; i += 4) {
        char token[9] = {0};
        char *end;
        memcpy(token, hex + 2*i, 8);
        const uint32_t word = (uint32_t)strtoul(token, &end, 16);
        if (*end)
            return 0;
        memcpy((char *)output + i, &word, sizeof(word));
    }
    return 1;
}

static int score(cfg_t *hw, const work_t *work, const char *label) {
    if (hw->bits_per_component != 8 || hw->native_420 || hw->native_422 ||
        work->s.groupCount > 16 || work->s.unitsPerGroup != 3 ||
        work->s.sliceWidth > 512 || work->base < 0 || work->base > work->s.sliceWidth)
        return 0;

    dsc_cfg_t cfg = {
        .bits_per_component = hw->bits_per_component,
        .bits_per_pixel = hw->bits_per_pixel,
        .initial_xmit_delay = hw->initial_xmit_delay,
        .vbr_enable = hw->vbr_enable,
        .rcb_bits = hw->rcb_bits,
        .chunk_size = hw->chunk_size,
        .mux_word_size = hw->mux_word_size,
        .dsc_version_minor = hw->dsc_version_minor,
        .convert_rgb = hw->convert_rgb,
        .slice_width = hw->slice_width,
        .pic_width = hw->pic_width,
        .slice_height = hw->slice_height,
        .flatness_min_qp = hw->flatness_min_qp,
        .flatness_max_qp = hw->flatness_max_qp,
        .somewhat_flat_qp_thresh = hw->somewhat_flat_qp_thresh,
        .somewhat_flat_qp_delta = hw->somewhat_flat_qp_delta,
        .full_ich_err_precision = hw->full_ich_err_precision,
    };
    dsce_io_VLCGroup state = { .isEncoder = 1, .numSsps = 3,
        .quantTableLuma = qlevel_luma_8bpc, .quantTableChroma = qlevel_chroma_8bpc,
    };
#define COPY(field) memcpy(&state.field, &work->s.field, sizeof(state.field))
    COPY(numBits); COPY(bufferFullness); COPY(forceMpp); COPY(pixelCount); COPY(numBitsChunk);
    COPY(quantizedResidual); COPY(quantizedResidualMid); COPY(rcSizeUnit); COPY(predictedSize);
    COPY(hPos); COPY(primaryQp); COPY(prevPrimaryQp); COPY(midpointSelected); COPY(ichSelected);
    COPY(prevIchSelected); COPY(ichLookup); COPY(origWithinQerr); COPY(cpntBitDepth); COPY(groupCount);
    COPY(firstFlat); COPY(prevFirstFlat); COPY(flatnessType); COPY(maxError); COPY(maxMidError);
    COPY(maxIchError); COPY(unitsPerGroup); COPY(unitStartHPos); COPY(unitCType); COPY(unitSspMap);
    COPY(ichIndexUnitMap); COPY(pixelsInGroup); COPY(ichIndicesInGroup); COPY(numComponents); COPY(sliceWidth);
#undef COPY

    int original[NUM_COMPONENTS][560] = {{0}};
    for (int c = 0; c < NUM_COMPONENTS; ++c) {
        state.origLine[c] = original[c];
        for (int i = 0; i < 32; ++i)
            original[c][work->base + i + PADDING_LEFT] = work->m.orig[c][i];
    }
    for (int n = 0; n < MAX_NUM_SSPS; ++n) {
        state.maxSeSize[n] = 64;
        fifo_init(&state.encBalanceFifo[n], 128);
        fifo_init(&state.seSizeFifo[n], 16);
    }
    unsigned char destination[64] = {0};
    unsigned char *cursor = destination;
    dsce_entropy_vlc_group(&cfg, &state, &cursor, 1);
    printf("%s %d %d %d", label, state.forceMpp, state.prevNumBits, state.numBits);
    for (int n = 0; n < MAX_NUM_SSPS; ++n) {
        printf(" %d", state.encBalanceFifo[n].fullness);
        fifo_free(&state.encBalanceFifo[n]);
        fifo_free(&state.seSizeFifo[n]);
    }
    putchar('\n');
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    FILE *in = fopen(argv[1], "r");
    if (!in)
        return 3;
    char id[100], config[848 + 1], request[7968 + 1];
    unsigned enable, init, preference;
    int scanned;
    while ((scanned = fscanf(in, "%99s %u %u %u %848s %7968s", id, &enable,
                              &init, &preference, config, request)) == 6) {
        cfg_t hw;
        work_t work;
        if (!enable || !init || preference || !unpack(config, &hw, sizeof(hw)) ||
            !unpack(request, &work, sizeof(work)) || !score(&hw, &work, id)) {
            fprintf(stderr, "Rejected group reference input %s\n", id);
            fclose(in);
            return 4;
        }
    }
    fclose(in);
    return scanned == EOF ? 0 : 5;
}
