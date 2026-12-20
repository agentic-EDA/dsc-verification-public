#include "slice_kernels.hpp"

#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

#ifdef DSC_MUX_RTL
#include "Vdsce_substream_mux.h"
#include "Vdsce_substream_mux___024root.h"
#endif

namespace {
void emit(const dsc::MuxPorts& p) {
    std::cout << p.push_ready << ' ' << p.drained << ' ' << p.quiescent << ' '
              << p.out_valid << ' ' << p.fault << ' ' << p.word << ' ' << unsigned(p.bytes)
              << ' ' << p.byte_count << ' ' << p.completed;
}
}

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    std::ifstream input(argv[1]);
    if (!input) return 3;
#ifdef DSC_MUX_RTL
    auto design=std::make_unique<Vdsce_substream_mux>();
#else
    dsc::Mux model;
#endif
    cfg_t cfg{};
    dsc::MuxInputs pins{};
    pins.config=&cfg;
    unsigned cycle=0;
    while (input >> pins.rst_n >> pins.clear >> pins.push_valid >> pins.flush >> pins.out_ready
                 >> cfg.bits_per_component >> cfg.mux_word_size >> cfg.native_422) {
        for (unsigned lane=0;lane<4;++lane)
            if (!(input >> pins.max_size[lane] >> pins.push_length[lane] >> pins.push_bits[lane]) ||
                pins.push_length[lane]>64 || pins.max_size[lane]>64) return 4;
        std::cout << cycle++ << ' ';
#ifdef DSC_MUX_RTL
        auto& d=*design;
        d.clk=0;
        d.rst_n=pins.rst_n;
        d.clear=pins.clear;
        d.push_valid=pins.push_valid;
        d.flush=pins.flush;
        d.out_ready=pins.out_ready;
        std::array<uint32_t,sizeof(cfg_t)/sizeof(uint32_t)> words{};
        std::memcpy(words.data(),&cfg,sizeof(cfg_t));
        for (unsigned i=0;i<words.size();++i) d.cfg[words.size()-1-i]=words[i];
        for (unsigned i=0;i<4;++i) {
            d.max_se_size[3-i]=pins.max_size[i];
            d.push_length[3-i]=pins.push_length[i];
            const auto offset=2*(3-i);
            d.push_bits[offset]=pins.push_bits[i];
            d.push_bits[offset+1]=pins.push_bits[i]>>32;
        }
        d.eval();
        emit({bool(d.push_ready),bool(d.drained),bool(d.quiescent),bool(d.out_valid),bool(d.fault),
              d.out_data,d.out_bytes,d.byte_count,d.completed_count});
        const auto& state=*d.rootp;
        std::cout << ' ' << +state.dsce_substream_mux__DOT__phase << ' '
                  << state.dsce_substream_mux__DOT__accepted_groups;
        for (unsigned lane=0;lane<4;++lane) std::cout << ' ' << state.dsce_substream_mux__DOT__size_count[lane];
        d.clk=1;
        d.eval();
#else
        emit(model.observe(pins));
        model.tick(pins);
#endif
        std::cout << '\n';
    }
#ifdef DSC_MUX_RTL
    design->final();
#endif
    return input.eof() && std::cout ? 0 : 5;
}
