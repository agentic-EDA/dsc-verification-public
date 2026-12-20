#pragma once
// Controller-only ABI projection of the pinned upstream generated interface.
// Enum values come from inputs/dsc/rtl/dsce_types_pkg.sv. Port/state field order
// follows the dsce_ctrl_next function and upstream tools/extract.py; no old run
// directory or prebuilt model library is linked. See source-lock.json for revisions.
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum DscCtrlPhase {
 DSC_PHASE_IDLE=0, DSC_PHASE_LOAD=1, DSC_PHASE_GROUP_INIT=2, DSC_PHASE_HISTORY=3,
 DSC_PHASE_PREDICT=4, DSC_PHASE_FLAT=5, DSC_PHASE_ICH=6, DSC_PHASE_NEXT_SAMPLE=7,
 DSC_PHASE_VLC_INIT=8, DSC_PHASE_VLC_UNIT=9, DSC_PHASE_MUX_START=10,
 DSC_PHASE_MUX_WAIT=11, DSC_PHASE_COMMIT=12, DSC_PHASE_OFFSET=13, DSC_PHASE_RATE=14,
 DSC_PHASE_NEXT_GROUP=15, DSC_PHASE_LINE_STORE=16, DSC_PHASE_BLOCK_SEARCH=17,
 DSC_PHASE_NEXT_LINE=18, DSC_PHASE_FLUSH_START=19, DSC_PHASE_FLUSH_WAIT=20,
 DSC_PHASE_VBR_DRAIN=21, DSC_PHASE_FINALIZE=22, DSC_PHASE_OUTPUT_DATA=23,
 DSC_PHASE_COMPLETE=24, DSC_PHASE_FAULT=25
};
typedef struct {
 uint8_t start;
 int32_t cfg_slice_width, cfg_native_422, cfg_native_420, cfg_slice_height, cfg_vbr_enable;
 uint8_t line_full, prediction_valid, mux_push_ready, mux_drained, drain_complete, output_drained, fault;
} DscCtrlInputs;
typedef struct { uint8_t phase; uint16_t group_base, row; uint8_t sample_index; } DscCtrlState;
void dsce_ctrl_next(const DscCtrlInputs*, const DscCtrlState*, DscCtrlState*);
#ifdef __cplusplus
}
#endif
