#pragma once
#include "reference_api.hpp"
#include <iostream>

inline bool read_inputs(std::istream& input, reference::Inputs& i) {
    return static_cast<bool>(input >> i.rst_n >> i.start >> i.line_full
        >> i.prediction_valid >> i.mux_push_ready >> i.mux_drained
        >> i.drain_complete >> i.output_drained >> i.fault
        >> i.width >> i.height >> i.native_422 >> i.native_420 >> i.vbr_enable);
}
inline bool read_inputs(reference::Inputs& i) { return read_inputs(std::cin,i); }
inline void print_outputs(const reference::Outputs& q) {
    std::cout << q.phase << ' ' << q.group_base << ' ' << q.row << ' '
              << q.sample_index << '\n';
}
