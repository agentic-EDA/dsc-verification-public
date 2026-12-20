#include "dsce_ctrl_abi.h"
// State ownership is per simulator process. model_step reproduces ControllerUnit::tick
// reset and register masks; the unmodified upstream function computes next state.
static DscCtrlState current{};
extern "C" void model_reset() { current = {}; }
extern "C" void model_step(int rst, int start, int full, int pred, int push,
 int mux, int drain, int output, int fault, int width, int height, int n422, int n420, int vbr,
 int* phase, int* base, int* row, int* sample) {
 DscCtrlInputs in{};
 in.start=start; in.cfg_slice_width=width; in.cfg_slice_height=height;
 in.cfg_native_422=n422; in.cfg_native_420=n420; in.cfg_vbr_enable=vbr;
 in.line_full=full; in.prediction_valid=pred; in.mux_push_ready=push;
 in.mux_drained=mux; in.drain_complete=drain; in.output_drained=output; in.fault=fault;
 DscCtrlState next{};
 if (rst) dsce_ctrl_next(&in, &current, &next);
 next.phase &= 31; next.sample_index &= 3;
 current=next;
 *phase=current.phase; *base=current.group_base; *row=current.row; *sample=current.sample_index;
}
