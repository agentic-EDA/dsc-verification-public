#include "Vslice_port_tb.h"
#include <iostream>

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    Vslice_port_tb rtl;
    char action;
    while (std::cin >> action) {
        if (action == 'D') {
            unsigned rst, start, full, prediction, push, mux, drain, output, fault;
            if (!(std::cin >> rst >> start >> full >> prediction >> push >> mux >> drain
                           >> output >> fault >> rtl.width >> rtl.height >> rtl.native_422
                           >> rtl.native_420 >> rtl.vbr_enable))
                return 3;
            rtl.rst_n = rst;
            rtl.start = start;
            rtl.line_full = full;
            rtl.prediction_valid = prediction;
            rtl.mux_push_ready = push;
            rtl.mux_drained = mux;
            rtl.drain_complete = drain;
            rtl.output_drained = output;
            rtl.fault = fault;
        } else if (action == 'R' || action == 'F') {
            rtl.clk = action == 'R';
        } else {
            return 4;
        }
        rtl.eval();
        std::cout << +rtl.phase << ' ' << rtl.group_base << ' ' << rtl.row << ' ' << +rtl.sample_index << '\n';
    }
    rtl.final();
    return std::cin.eof() ? 0 : 3;
}
