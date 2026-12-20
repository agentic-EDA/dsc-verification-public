// Adapt a hardware work_t snapshot to the pinned project's single-sample PredictionLoop.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "slang_abi.h"
#include "dsce_pred_quant_recon.h"
#include "project_qlevel_tables.h"

void dsce_pred_quant_recon_active(const cfg_t *, const work_t *, work_t *);

static int unpack(const char *hex, void *storage, size_t bytes)
{
    const size_t digits = strlen(hex);
    if (!digits || digits > bytes * 2)
        return 0;
    const size_t padding = bytes * 2 - digits;
    for (size_t i = 0; i < bytes; i += 4) {
        char word[9] = "00000000";
        for (size_t d = 0; d < 8; ++d)
            if (2 * i + d >= padding)
                word[d] = hex[2 * i + d - padding];
        char *end;
        const uint32_t value = (uint32_t)strtoul(word, &end, 16);
        if (*end)
            return 0;
        memcpy((char *)storage + i, &value, 4);
    }
    return 1;
}

static int window_index(int x, int base, int offset)
{
    const int index = x - base + offset;
    return index < 0 ? 0 : index > 31 ? 31 : index;
}

static int oracle(const cfg_t *hw, const work_t *req, work_t *result, const work_t *candidate)
{
    // Upper bounds reflect the archived project/controller configuration and make
    // the C line-pointer and quantizer table domains explicit.
    enum { MAX_X = 2048, LINE = MAX_X + PADDING_LEFT + PADDING_RIGHT + 8 };
    if (req->x < 0 || req->x > MAX_X || req->y < 0 || req->y > 2048 ||
        req->sample_index < 0 || req->sample_index >= SAMPLES_PER_UNIT ||
        req->s.unitsPerGroup < 1 || req->s.unitsPerGroup > MAX_UNITS_PER_GROUP ||
        req->qp < 0 || req->qp >= 2 * hw->bits_per_component || hw->dsc_version_minor != 2)
        return -1;
    static const int *luma[] = {qlevel_luma_8bpc, qlevel_luma_10bpc, qlevel_luma_12bpc,
                                qlevel_luma_14bpc, qlevel_luma_16bpc};
    static const int *chroma[] = {qlevel_chroma_8bpc, qlevel_chroma_10bpc, qlevel_chroma_12bpc,
                                  qlevel_chroma_14bpc, qlevel_chroma_16bpc};
    if (hw->bits_per_component < 8 || hw->bits_per_component > 16 || hw->bits_per_component % 2)
        return -1;
    dsc_cfg_t config = {0};
    config.bits_per_component = hw->bits_per_component;
    config.native_420 = hw->native_420;
    config.dsc_version_minor = hw->dsc_version_minor;
    config.full_ich_err_precision = hw->full_ich_err_precision;

    dsce_io_PredictionLoop state = {0};
    state.isEncoder = 1;
    state.quantTableLuma = luma[(hw->bits_per_component - 8) / 2];
    state.quantTableChroma = chroma[(hw->bits_per_component - 8) / 2];
    state.unitsPerGroup = req->s.unitsPerGroup;
    memcpy(state.cpntBitDepth, req->s.cpntBitDepth, sizeof(state.cpntBitDepth));
    memcpy(state.unitCType, req->s.unitCType, sizeof(state.unitCType));
    memcpy(state.leftRecon, req->s.leftRecon, sizeof(state.leftRecon));
    memcpy(state.quantizedResidual, req->s.quantizedResidual, sizeof(state.quantizedResidual));
    memcpy(state.maxError, req->s.maxError, sizeof(state.maxError));
    memcpy(state.maxMidError, req->s.maxMidError, sizeof(state.maxMidError));

    int current[NUM_COMPONENTS][LINE], previous[NUM_COMPONENTS + 1][LINE], original[NUM_COMPONENTS][LINE];
    PRED_TYPE kinds[LINE] = {PT_MAP};
    if (req->m.pred_sel < PT_MAP || req->m.pred_sel > PT_BLOCK + 15)
        return -1;
    kinds[req->x / PRED_BLK_SIZE] = (PRED_TYPE)req->m.pred_sel;
    state.prevLinePred = kinds;
    for (int c = 0; c < NUM_COMPONENTS; ++c) {
        state.currLine[c] = current[c];
        state.origLine[c] = original[c];
        for (int j = 0; j < LINE; ++j) {
            current[c][j] = req->m.curr[c][window_index(j - PADDING_LEFT, req->base, 16)];
            original[c][j] = req->m.orig[c][window_index(j - PADDING_LEFT, req->base, 0)];
        }
    }
    // Native 4:2:0 additionally observes the next chroma bank on odd rows.
    for (int bank = 0; bank < NUM_COMPONENTS; ++bank) {
        state.prevLine[bank] = previous[bank];
        for (int j = 0; j < LINE; ++j)
            previous[bank][j] = req->m.prev[bank][window_index(j - PADDING_LEFT, req->base, 16)];
    }

    dsce_io_SamplePredict predictor = {0};
    memcpy(predictor.unitCType, state.unitCType, sizeof(predictor.unitCType));
    memcpy(predictor.cpntBitDepth, state.cpntBitDepth, sizeof(predictor.cpntBitDepth));
    memcpy(predictor.quantizedResidual, state.quantizedResidual, sizeof(predictor.quantizedResidual));
    dsce_io_MapQpToQlevel levels = {.quantTableLuma = state.quantTableLuma, .quantTableChroma = state.quantTableChroma};
    dsce_io_MaxResidualSize residual = {.quantTableLuma = state.quantTableLuma, .quantTableChroma = state.quantTableChroma};
    dsce_io_FindMidpoint midpoint = {0};
    memcpy(levels.cpntBitDepth, state.cpntBitDepth, sizeof(levels.cpntBitDepth));
    memcpy(residual.cpntBitDepth, state.cpntBitDepth, sizeof(residual.cpntBitDepth));
    memcpy(midpoint.cpntBitDepth, state.cpntBitDepth, sizeof(midpoint.cpntBitDepth));
    memcpy(midpoint.leftRecon, state.leftRecon, sizeof(midpoint.leftRecon));
    const int sample = req->sample_index, pos = req->x + PADDING_LEFT;
    const int slot = window_index(req->x, req->base, 16);
    int prediction[MAX_UNITS_PER_GROUP], mid[MAX_UNITS_PER_GROUP], level[MAX_UNITS_PER_GROUP];
    int bank[MAX_UNITS_PER_GROUP], kind[MAX_UNITS_PER_GROUP], bound[MAX_UNITS_PER_GROUP];
    for (int u = 0; u < state.unitsPerGroup; ++u) {
        const int c = state.unitCType[u];
        // The packed lane contract has one unit per active component.
        if (c != u || c >= NUM_COMPONENTS || state.cpntBitDepth[c] < 8 || state.cpntBitDepth[c] > 17)
            return -1;
        const int chroma420 = hw->native_420 && c == 2;
        bank[u] = chroma420 ? c + req->y % 2 : c;
        kind[u] = chroma420 ? (req->y <= 1 ? PT_LEFT : PT_MAP) : (req->y == 0 ? PT_LEFT : kinds[req->x / PRED_BLK_SIZE]);
        level[u] = dsce_pred_quant_recon_map_qp_to_qlevel(&config, &levels, req->qp, c);
        bound[u] = dsce_pred_quant_recon_max_residual_size(&config, &residual, c, req->qp);
        prediction[u] = dsce_pred_quant_recon_sample_predict(&predictor, previous[bank[u]], current[c],
                                                              req->x, (PRED_TYPE)kind[u], level[u], u);
        mid[u] = dsce_pred_quant_recon_find_midpoint(&midpoint, c, level[u]);
    }

    dsce_pred_quant_recon_prediction_loop(&config, &state, req->x, req->y, sample, req->qp);
    for (int u = 0; u < state.unitsPerGroup; ++u) {
        const int c = state.unitCType[u];
        result->s.quantizedResidual[u][sample] = state.quantizedResidual[u][sample];
        result->s.quantizedResidualMid[u][sample] = state.quantizedResidualMid[u][sample];
        result->s.midpointRecon[u][sample] = state.midpointRecon[u][sample];
        result->s.maxError[u] = state.maxError[u];
        result->s.maxMidError[u] = state.maxMidError[u];
        result->m.curr[c][slot] = current[c][pos];
        if (candidate != NULL) printf("U %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", u, c, slot,
               state.cpntBitDepth[c], level[u], bound[u], bank[u], kind[u], original[c][pos], prediction[u], mid[u],
               req->s.maxError[u], req->s.maxMidError[u], hw->full_ich_err_precision,
               candidate->s.quantizedResidual[u][sample], candidate->s.quantizedResidualMid[u][sample],
               candidate->s.midpointRecon[u][sample], candidate->m.curr[c][slot],
               candidate->s.maxError[u], candidate->s.maxMidError[u],
               result->s.quantizedResidual[u][sample], result->s.quantizedResidualMid[u][sample],
               result->s.midpointRecon[u][sample], result->m.curr[c][slot], result->s.maxError[u], result->s.maxMidError[u]);
    }
    return 0;
}

#ifdef DSC_PQR_SELECTION_PROBE
void dsc_pqr_selection_probe(int unit, int component, int predictor, int bank, int prediction)
{
    printf("M %d %d %d %d %d\n", unit, component, predictor, bank, prediction);
}
#endif

int main(void)
{
    cfg_t cfg;
    work_t request, expected, candidate;
    unsigned active;
    char cfg_hex[849], req_hex[7969];
    unsigned ordinal = 0;
    while (scanf("%u %848s %7968s", &active, cfg_hex, req_hex) == 3) {
        if (active > 1 || !unpack(cfg_hex, &cfg, sizeof(cfg)) || !unpack(req_hex, &request, sizeof(request)))
            return 2;
        expected = candidate = request;
        printf("V %u %u %d %d %d %d %d %d %d\n", ++ordinal, active, cfg.bits_per_component,
               cfg.native_420, cfg.native_422, request.x, request.y, request.sample_index, request.qp);
        if (active) {
            // Validate the domain before invoking either side.
            if (oracle(&cfg, &request, &expected, NULL)) {
                puts("S outside_project_adapter_domain");
                continue;
            }
            dsce_pred_quant_recon_active(&cfg, &request, &candidate);
            if (oracle(&cfg, &request, &expected, &candidate))
                return 3;
        }
        printf("E %u\n", memcmp(&expected, &candidate, sizeof(expected)) == 0);
    }
    return feof(stdin) ? 0 : 2;
}
