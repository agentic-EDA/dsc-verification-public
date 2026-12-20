#include "dsce_ctrl_abi.h"

void dsce_ctrl_next(const DscCtrlInputs *in, const DscCtrlState *current, DscCtrlState *next)
{
    *next = *current;

    unsigned width = (unsigned)in->cfg_slice_width >> !!(in->cfg_native_422 || in->cfg_native_420);

    if (in->fault) {
        next->phase = DSC_PHASE_FAULT;
        return;
    }

    switch (current->phase) {
    case DSC_PHASE_IDLE:
        if (in->start) {
            next->phase = DSC_PHASE_LOAD;
            next->group_base = 0;
            next->row = 0;
            next->sample_index = 0;
        }
        break;
    case DSC_PHASE_LOAD:
        if (in->line_full)
            next->phase = DSC_PHASE_GROUP_INIT;
        break;
    case DSC_PHASE_GROUP_INIT:
        if (current->row == 0 || in->prediction_valid) {
            next->sample_index = 0;
            next->phase = DSC_PHASE_PREDICT;
        }
        break;
    case DSC_PHASE_PREDICT:
        if (current->sample_index == 2 ||
            (unsigned)(current->group_base + current->sample_index + 1) == width) {
            next->phase = DSC_PHASE_VLC_INIT;
        } else {
            next->sample_index = (uint8_t)(current->sample_index + 1);
        }
        break;
    case DSC_PHASE_VLC_INIT:
        next->phase = DSC_PHASE_VLC_UNIT;
        break;
    case DSC_PHASE_VLC_UNIT:
        if (in->mux_push_ready)
            next->phase = DSC_PHASE_COMMIT;
        break;
    case DSC_PHASE_COMMIT:
        next->phase = DSC_PHASE_RATE;
        break;
    case DSC_PHASE_RATE:
        if ((unsigned)(current->group_base + 3) >= width) {
            next->phase = DSC_PHASE_NEXT_LINE;
        } else {
            next->group_base = (uint16_t)(current->group_base + 3);
            next->phase = DSC_PHASE_GROUP_INIT;
        }
        break;
    case DSC_PHASE_NEXT_LINE:
        if ((int)current->row + 1 == in->cfg_slice_height) {
            next->phase = DSC_PHASE_FLUSH_WAIT;
        } else {
            next->row = (uint16_t)(current->row + 1);
            next->group_base = 0;
            next->phase = DSC_PHASE_LOAD;
        }
        break;
    case DSC_PHASE_FLUSH_WAIT:
        if (in->mux_drained)
            next->phase = (in->cfg_vbr_enable != 0) ? DSC_PHASE_VBR_DRAIN : DSC_PHASE_FINALIZE;
        break;
    case DSC_PHASE_VBR_DRAIN:
        if (in->drain_complete)
            next->phase = DSC_PHASE_FINALIZE;
        break;
    case DSC_PHASE_FINALIZE:
        next->phase = DSC_PHASE_OUTPUT_DATA;
        break;
    case DSC_PHASE_OUTPUT_DATA:
        if (in->output_drained)
            next->phase = DSC_PHASE_COMPLETE;
        break;
    case DSC_PHASE_COMPLETE:
        next->phase = DSC_PHASE_IDLE;
        break;
    case DSC_PHASE_FAULT:
        next->phase = DSC_PHASE_FAULT;
        break;
    default:
        next->phase = DSC_PHASE_FAULT;
        break;
    }
}
