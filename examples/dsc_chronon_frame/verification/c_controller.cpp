#include "controller_io.hpp"
#include "slice_ctrl.h"

int main() {
    reference::Inputs inputs;
    dsce_fhd_control model{};
    char command;
    while (std::cin >> command) {
        if (command == 'D') {
            if (!read_inputs(inputs)) return 3;
        } else if (command == 'R') {
            if (!inputs.rst_n) {
                dsce_fhd_ctrl_reset(&model);
            } else {
                dsc_cfg_t cfg{};
                cfg.slice_width = inputs.width;
                cfg.slice_height = inputs.height;
                cfg.native_422 = inputs.native_422;
                cfg.native_420 = inputs.native_420;
                cfg.vbr_enable = inputs.vbr_enable;
                const int flags[8] = {int(inputs.start), int(inputs.line_full),
                    int(inputs.prediction_valid), int(inputs.mux_push_ready),
                    int(inputs.mux_drained), int(inputs.drain_complete),
                    int(inputs.output_drained), int(inputs.fault)};
                dsce_fhd_ctrl_step(&model,&cfg,flags);
            }
        } else if (command != 'F') {
            return 4;
        }
        print_outputs({model.phase, model.base & 0xffffu,
                       model.row & 0xffffu, model.sample & 3u});
    }
}
