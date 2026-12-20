#include "flatness_api.h"
#include "pixel_frontend_api.hpp"
#include "slice_kernels.hpp"

#include <charconv>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#if defined(DSC_RTL_FLAT)
#include "Vdsce_flatness.h"
using Target = Vdsce_flatness;
#elif defined(DSC_RTL_ICH)
#include "Vdsce_ich.h"
using Target = Vdsce_ich;
#elif defined(DSC_RTL_MODE)
#include "Vdsce_mode_select.h"
using Target = Vdsce_mode_select;
#elif defined(DSC_RTL_FRONTEND)
#include "Vdsce_pixel_frontend.h"
using Target = Vdsce_pixel_frontend;
#elif defined(DSC_RTL_RATE)
#include "Vdsce_rate_control.h"
using Target = Vdsce_rate_control;
#elif defined(DSC_RTL_ENTROPY)
#include "Vdsce_entropy.h"
using Target = Vdsce_entropy;
#endif

namespace {
template<class Field>
using Words = std::array<std::uint32_t, sizeof(Field)/sizeof(std::uint32_t)>;

template<class Field>
Words<Field> words_from_hex(const std::string& text) {
    Words<Field> words{};
    if (text.size() != words.size()*8) throw std::runtime_error("incorrect packed hex width");
    for (std::size_t i=0;i<words.size();++i) {
        const char* p=text.data()+i*8;
        const auto result=std::from_chars(p,p+8,words[i],16);
        if (result.ec!=std::errc{} || result.ptr!=p+8) throw std::runtime_error("invalid packed hex");
    }
    return words;
}

template<class Field>
Field read_struct(const std::string& text) {
    const auto words=words_from_hex<Field>(text);
    Field data{};
    std::memcpy(&data,words.data(),sizeof(data));
    return data;
}

template<class Field>
void write_struct(const Field& data) {
    Words<Field> words{};
    std::memcpy(words.data(),&data,sizeof(data));
    for (auto word : words) std::cout << std::setw(8) << std::setfill('0') << std::hex << word;
}

#ifdef DSC_DATAPATH_RTL
template<class Field, class Pin>
void drive(Pin& pin, const std::string& text) {
    const auto words=words_from_hex<Field>(text);
    if (words.size()!=pin.size()) throw std::runtime_error("design does not match packed type");
    for (std::size_t i=0;i<words.size();++i) pin[words.size()-1-i]=words[i];
}

template<class Pin>
void packed_result(const Pin& pin) {
    for (std::size_t i=pin.size();i>0;--i)
        std::cout << std::setw(8) << std::setfill('0') << std::hex << pin[i-1];
}
#endif

void print_codes(const dsc::Code& code) {
    for (const auto value : code.bits)
        std::cout << ' ' << std::hex << std::setw(16) << std::setfill('0') << std::uint64_t(value >> 64)
                  << std::setw(16) << std::uint64_t(value);
    for (auto length : code.length) std::cout << ' ' << std::dec << length;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc!=3) throw std::runtime_error("usage: datapath <module> <vectors.tsv>");
        const std::string module(argv[1]);
        std::ifstream vectors(argv[2]);
        if (!vectors) throw std::runtime_error("cannot open vectors");
#ifdef DSC_DATAPATH_RTL
        auto dut=std::make_unique<Target>();
#endif
        if (module=="frontend") {
#if defined(DSC_RTL_FRONTEND) || !defined(DSC_DATAPATH_RTL)
            unsigned depth{}, rgb{};
            std::array<std::uint16_t,4> p{};
            std::string label;
            while (vectors >> label >> depth >> rgb >> p[0] >> p[1] >> p[2] >> p[3]) {
                std::cout << std::dec << label;
#if defined(DSC_RTL_FRONTEND)
                cfg_t cfg{};
                cfg.bits_per_component=depth;
                cfg.convert_rgb=rgb;
                Words<cfg_t> words{};
                std::memcpy(words.data(),&cfg,sizeof(cfg));
                for (std::size_t i=0;i<words.size();++i) dut->cfg[words.size()-1-i]=words[i];
                dut->pixels=0;
                for (auto value : p) dut->pixels=(dut->pixels<<16)|value;
                dut->eval();
                for (unsigned n=0;n<4;++n) std::cout << ' ' << dut->samples[3-n];
#else
                for (auto value : dsc::pixel_frontend(rgb,depth,p)) std::cout << ' ' << value;
#endif
                std::cout << '\n';
            }
#else
            throw std::runtime_error("frontend requires the frontend design");
#endif
        } else {
#if !defined(DSC_RTL_FRONTEND)
            unsigned en{}, aux{}, extra{};
            std::string label, cfg, request;
            while (vectors >> label >> en >> aux >> extra >> cfg >> request) {
                std::cout << label << ' ';
#ifdef DSC_DATAPATH_RTL
                dut->enable=en;
                drive<cfg_t>(dut->cfg,cfg);
                drive<work_t>(dut->request,request);
#if defined(DSC_RTL_ICH)
                dut->query_mode=aux;
#elif defined(DSC_RTL_MODE)
                dut->decide_enable=aux;
#elif defined(DSC_RTL_RATE)
                dut->operation=aux;
#elif defined(DSC_RTL_ENTROPY)
                dut->initialize_group=aux;
                dut->ich_preferred=extra;
#endif
                dut->eval();
                packed_result(dut->result);
#if defined(DSC_RTL_MODE)
                std::cout << ' ' << std::dec << unsigned(dut->ich_preferred);
#elif defined(DSC_RTL_ENTROPY)
                dsc::Code code{};
                // code_t consists of four packed 128-bit words followed by four lengths.
                for (unsigned lane=0;lane<4;++lane) {
                    dsc::Wide bits=0;
                    const auto offset=4+(3-lane)*4;
                    for (unsigned n=4;n>0;--n) bits=(bits<<32)|dut->code[offset+n-1];
                    code.bits[lane]=bits;
                    code.length[lane]=dut->code[3-lane];
                }
                print_codes(code);
#endif
#else
                const auto c=read_struct<cfg_t>(cfg);
                const auto w=read_struct<work_t>(request);
                if (module=="flat") {
                    work_t out{};
                    flatness_step(en,&c,&w,&out);
                    write_struct(out);
                } else if (module=="ich") {
                    write_struct(dsc::ich(en,aux,c,w));
                } else if (module=="mode") {
                    write_struct(en ? dsc::commit_mode(w) : w);
                    std::cout << ' ' << std::dec << (aux && dsc::choose_mode(c,w));
                } else if (module=="rate") {
                    write_struct(en ? dsc::rate_control(aux,c,w) : w);
                } else if (module=="entropy") {
                    const auto out=dsc::entropy(en,aux,extra,c,w);
                    write_struct(out.work);
                    print_codes(out.code);
                } else throw std::runtime_error("unknown datapath module");
#endif
                std::cout << '\n';
            }
#else
            throw std::runtime_error("incorrect datapath module");
#endif
        }
#ifdef DSC_DATAPATH_RTL
        dut->final();
#endif
        return vectors.eof() && std::cout ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
