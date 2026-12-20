#include "cfg_pps_api.hpp"

#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#ifdef DSC_CFG_RTL
#include "Vdsce_cfg_pps.h"
#include "Vdsce_cfg_pps___024root.h"
#include "verilated_cov.h"
#endif

namespace {
using ConfigWords=std::array<std::uint32_t,sizeof(cfg_t)/sizeof(std::uint32_t)>;

ConfigWords config(std::string path) {
    std::ifstream input(path);
    std::string line;
    ConfigWords words{};
    if (!(input>>line) || line.size()!=words.size()*8)
        throw std::runtime_error("failed to read packed configuration");
    for (unsigned n=0;n<words.size();++n) words[n]=std::stoul(line.substr(n*8,8),nullptr,16);
    return words;
}

std::uint64_t hash_config(const ConfigWords& words) {
    std::uint64_t value=14695981039346656037ull;
    for (auto word:words) value=(value^word)*1099511628211ull;
    return value;
}
}

int main(int argc,char** argv) {
    try {
        if (argc!=5 && argc!=6) return 2;
        std::ifstream drives(argv[1]);
        if (!drives) return 3;
        const std::array<ConfigWords,4> choices{ConfigWords{},config(argv[2]),config(argv[3]),config(argv[4])};
#ifdef DSC_CFG_RTL
        Vdsce_cfg_pps model;
#else
        dsc::CfgPps model(512,24,131072);
#endif
        unsigned source=0,cycle=0;
        bool reset, allow, valid, ready;
        while (drives>>reset>>allow>>valid>>ready>>source) {
            if (source>=choices.size()) return 4;
            const auto& selected=choices[source];
            ConfigWords state{};
            std::cout << cycle++;
#ifdef DSC_CFG_RTL
            model.clk=0;
            model.rst_n=reset; model.allow_config=allow; model.cfg_valid=valid; model.pps_ready=ready;
            for (unsigned i=0;i<state.size();++i) model.cfg_input[state.size()-1-i]=selected[i];
            model.eval();
            for (unsigned i=0;i<state.size();++i) state[i]=model.cfg[state.size()-1-i];
            std::cout << ' ' << +model.cfg_ready << ' ' << +model.configured << ' ' << +model.fault
                      << ' ' << +model.pps_valid << ' ' << +model.pps_data << ' '
                      << model.rootp->dsce_cfg_pps__DOT__byte_index << ' ' << hash_config(state);
            model.clk=1;
            model.eval();
#else
            dsc::CfgPpsInputs input{reset,allow,valid,ready,{}};
            std::memcpy(&input.payload,selected.data(),sizeof(cfg_t));
            const auto p=model.observe(input);
            std::memcpy(state.data(),&p.cfg,sizeof(cfg_t));
            std::cout << ' ' << p.cfg_ready << ' ' << p.configured << ' ' << p.fault
                      << ' ' << p.pps_valid << ' ' << +p.pps_data << ' '
                      << model.byte_index() << ' ' << hash_config(state);
            model.tick(input);
#endif
            std::cout << '\n';
        }
#ifdef DSC_CFG_RTL
        model.final();
        if (argc==6) model.contextp()->coveragep()->write(argv[5]);
#endif
        return drives.eof() && std::cout ? 0 : 5;
    } catch (const std::exception& problem) {
        std::cerr << problem.what() << '\n';
        return 1;
    }
}
