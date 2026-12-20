#include "band_api.hpp"
#include "line_buffer_api.hpp"
#include "output_buffer_api.hpp"
#include "pixel_buffer_api.hpp"

#include <cstddef>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

#if defined(DSC_RTL_BAND)
#include "Vdsce_band_input.h"
using Target = Vdsce_band_input;
#elif defined(DSC_RTL_LINE)
#include "Vdsce_line_buffer.h"
#include "Vdsce_line_buffer___024root.h"
using Target = Vdsce_line_buffer;
#elif defined(DSC_RTL_OUTPUT)
#include "Vdsce_output_buffer.h"
using Target = Vdsce_output_buffer;
#elif defined(DSC_RTL_PIXEL)
#include "Vdsce_pixel_buffer.h"
#include "Vdsce_pixel_buffer___024root.h"
using Target = Vdsce_pixel_buffer;
#endif

namespace {
template <class Value> bool read_row(std::istream& input, Value& pins);

template <class... Fields>
bool read_fields(std::istream& input, Fields&... fields) {
    std::string line;
    if (!std::getline(input, line)) return false;
    std::istringstream row(line);
    if (!(row >> ... >> fields)) throw std::runtime_error("invalid stimulus row: " + line);
    row >> std::ws;
    if (!row.eof()) throw std::runtime_error("unexpected stimulus columns: " + line);
    return true;
}

template <class... Fields>
void emit(std::ostream& stream, const Fields&... fields) {
    ((stream << ' ' << +fields), ...);
}

template <class Window>
void emit_window(std::ostream& stream, const Window& window) {
    for (const auto& channel : window)
        for (const auto value : channel) emit(stream, value);
}

#if defined(DSC_RTL_BAND) || !defined(DSC_RTL)
template <> bool read_row(std::istream& in, dsc::BandInputs& p) {
    return read_fields(in, p.rst_n, p.clear, p.in_valid, p.release_valid, p.release_bank,
                       p.frame_width, p.frame_height, p.band_height, p.in_data,
                       p.read_valid[0], p.read_valid[1], p.read_bank[0], p.read_bank[1],
                       p.read_address[0], p.read_address[1]);
}
void write(std::ostream& out, const dsc::BandOutputs& p) {
    emit(out,p.in_ready,p.full[0],p.full[1],p.index[0],p.index[1],p.y[0],p.y[1],p.read_data[0],p.read_data[1]);
}
#endif

#if defined(DSC_RTL_LINE) || !defined(DSC_RTL)
template <> bool read_row(std::istream& in, dsc::LineBufferInputs& p) {
    // Width and format are supplied once in main. Requests carry position, clocks and data.
    auto& a = p.commit_samples;
    return read_fields(in, p.rst_n, p.clear, p.commit, p.advance, p.commit_base, p.commit_count,
                       p.read_base, p.bp_base, a[0][0], a[0][1], a[0][2], a[0][3],
                       a[1][0], a[1][1], a[1][2], a[1][3], a[2][0], a[2][1], a[2][2], a[2][3]);
}
void write(std::ostream& out, const dsc::LineBufferOutputs& p) {
    emit_window(out, p.current);
    emit_window(out, p.previous);
    emit_window(out, p.block_prediction);
}
#endif

#if defined(DSC_RTL_PIXEL) || !defined(DSC_RTL)
template <> bool read_row(std::istream& in, dsc::PixelBufferInputs& p) {
    auto& a = p.samples;
    return read_fields(in, p.rst_n, p.clear, p.release, p.in_valid, p.line_width, p.slice_height, p.read_base,
                       a[0], a[1], a[2], a[3]);
}
void write(std::ostream& out, const dsc::PixelBufferPorts& p) {
    emit(out,p.in_ready,p.line_full,p.line_index);
    emit_window(out,p.window);
}
#endif

#if defined(DSC_RTL_OUTPUT) || !defined(DSC_RTL)
template <> bool read_row(std::istream& in, dsc::OutputBufferInputs& p) {
    unsigned byte_count = 0;
    const bool read = read_fields(in, p.rst_n, p.clear, p.in_valid, p.write_chunk, p.seal, p.vbr,
                                  p.out_ready, p.chunk_ready, p.in_data, byte_count, p.seal_bytes,
                                  p.chunk_index, p.chunk_size, p.seal_chunks, p.cbr_chunk_size);
    if (byte_count > 8) throw std::runtime_error("test inputs must contain legal byte counts");
    p.in_bytes = static_cast<std::uint8_t>(byte_count);
    return read;
}
void write(std::ostream& out, const dsc::OutputBufferPorts& p) {
    emit(out,p.in_ready,p.out_valid,p.chunk_valid,p.drained,p.fault,p.written_bytes,p.high_watermark,p.chunk_data,p.out_data);
}
#endif

#ifndef DSC_RTL
template <class Module, class Pins>
void replay(std::ostream& out, std::istream& files, Module& model, Pins pins) {
    for (unsigned cycle = 0; read_row(files, pins); ++cycle) {
        out << cycle;
        write(out, model.observe(pins));
        out << '\n';
        model.tick(pins);
    }
}
#else

#if defined(DSC_RTL_LINE) || defined(DSC_RTL_PIXEL)
template<class Words, class Window> void unpack(const Words& packed, Window& window) {
    auto word = packed.size();
    for (auto& channel : window)
        for (auto& sample : channel) sample = packed[--word];
}
#endif

#if defined(DSC_RTL_BAND)
void drive(Target& t, const dsc::BandInputs& p) {
    t.rst_n=p.rst_n; t.clear=p.clear; t.in_valid=p.in_valid; t.release_valid=p.release_valid;
    t.release_bank=p.release_bank; t.frame_width=p.frame_width; t.frame_height=p.frame_height;
    t.band_height=p.band_height; t.in_data=p.in_data;
    t.read_valid=(unsigned(p.read_valid[0]) << 0) | (unsigned(p.read_valid[1]) << 1);
    t.read_bank=(unsigned(p.read_bank[0]) << 0) | (unsigned(p.read_bank[1]) << 1);
    t.read_address=(unsigned(p.read_address[0]) << 16) | p.read_address[1];
}
void sample(std::ostream& out, const Target& t) {
    dsc::BandOutputs p{bool(t.in_ready)};
    for (unsigned lane = 0; lane < 2; ++lane) {
        const unsigned slot = 1 - lane;
        p.full[lane] = (t.band_full >> lane) & 1u;
        p.index[lane] = t.band_index >> (slot*16);
        p.y[lane] = t.band_y >> (slot*16);
        p.read_data[lane] = (std::uint64_t(t.read_data[slot*2+1]) << 32) | t.read_data[slot*2];
    }
    write(out, p);
}
#elif defined(DSC_RTL_LINE)
void drive(Target& t, const dsc::LineBufferInputs& p) {
    t.rst_n=p.rst_n; t.clear_slice=p.clear; t.commit_valid=p.commit; t.advance_line=p.advance;
    t.commit_base=p.commit_base; t.commit_count=p.commit_count; t.read_base=p.read_base; t.bp_base=p.bp_base;
    std::array<std::uint32_t,sizeof(cfg_t)/sizeof(std::uint32_t)> words{};
    std::memcpy(words.data(), p.cfg, sizeof(cfg_t));
    for (unsigned i=0; i<words.size(); ++i) t.cfg[words.size()-1-i]=words[i];
    unsigned slot=12;
    for (const auto& sample : p.commit_samples)
        for (auto v : sample) t.commit_samples[--slot]=v;
}
void sample(std::ostream& out, const Target& t) {
    dsc::LineBufferOutputs p{};
    unpack(t.current_window, p.current);
    unpack(t.previous_window, p.previous);
    unpack(t.bp_window, p.block_prediction);
    write(out, p);
    emit(out, t.rootp->dsce_line_buffer__DOT__row, t.rootp->dsce_line_buffer__DOT__write_bank);
}
#elif defined(DSC_RTL_PIXEL)
void drive(Target& t, const dsc::PixelBufferInputs& p) {
    t.rst_n=p.rst_n; t.clear_slice=p.clear; t.release_line=p.release; t.in_valid=p.in_valid;
    t.line_width=p.line_width; t.slice_height=p.slice_height; t.read_base=p.read_base;
    for (unsigned i=0; i<p.samples.size(); ++i) t.in_samples[3-i]=p.samples[i];
}
void sample(std::ostream& out, const Target& t) {
    dsc::PixelBufferPorts p{bool(t.in_ready), bool(t.line_full), t.line_index};
    unpack(t.window_data,p.window);
    write(out,p);
    const auto& state=*t.rootp;
    emit(out,state.dsce_pixel_buffer__DOT__fill, state.dsce_pixel_buffer__DOT__written_rows,
         state.dsce_pixel_buffer__DOT__write_bank, state.dsce_pixel_buffer__DOT__read_bank);
}
#elif defined(DSC_RTL_OUTPUT)
void drive(Target& t, const dsc::OutputBufferInputs& p) {
    t.rst_n=p.rst_n; t.clear=p.clear; t.in_valid=p.in_valid; t.chunk_write=p.write_chunk;
    t.seal=p.seal; t.vbr=p.vbr; t.out_ready=p.out_ready; t.chunk_ready=p.chunk_ready;
    t.in_data=p.in_data; t.in_bytes=p.in_bytes; t.seal_bytes=p.seal_bytes; t.chunk_index=p.chunk_index;
    t.chunk_size=p.chunk_size; t.seal_chunks=p.seal_chunks; t.cbr_chunk_size=p.cbr_chunk_size;
}
void sample(std::ostream& out, const Target& t) {
    write(out,{bool(t.in_ready), bool(t.out_valid), bool(t.chunk_valid), bool(t.drained), bool(t.fault),
               t.written_bytes,t.high_watermark,t.chunk_data,t.out_data});
}
#endif

template <class Pins>
void replay(std::ostream& out, std::istream& files, Target& model, Pins pins) {
    for (unsigned cycle = 0; read_row(files, pins); ++cycle) {
        model.clk=0;
        drive(model,pins);
        model.eval();
        out << cycle;
        sample(out,model);
        out << '\n';
        model.clk=1;
        model.eval();
    }
    model.final();
}
#endif
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 4) throw std::runtime_error("usage: replay <module> <vectors.tsv> <width>");
        std::ifstream input(argv[2]);
        if (!input) throw std::runtime_error("cannot read vector file");
        const std::string name(argv[1]);
        cfg_t config{};
        config.bits_per_component=8;
        config.linebuf_depth=8;
        config.slice_width=std::stoi(argv[3]);
#ifdef DSC_RTL
        auto model=std::make_unique<Target>();
#endif
#if defined(DSC_RTL_BAND)
        if (name!="band") throw std::runtime_error("incorrect built module");
        replay(std::cout,input,*model,dsc::BandInputs{});
#elif defined(DSC_RTL_LINE)
        if (name!="line") throw std::runtime_error("incorrect built module");
        dsc::LineBufferInputs pins{};
        pins.cfg=&config;
        replay(std::cout,input,*model,pins);
#elif defined(DSC_RTL_PIXEL)
        if (name!="pixel") throw std::runtime_error("incorrect built module");
        replay(std::cout,input,*model,dsc::PixelBufferInputs{});
#elif defined(DSC_RTL_OUTPUT)
        if (name!="output") throw std::runtime_error("incorrect built module");
        replay(std::cout,input,*model,dsc::OutputBufferInputs{});
#else
        if (name=="band") {
            dsc::BandInput band(1920,24);
            replay(std::cout,input,band,dsc::BandInputs{});
        } else if (name=="line") {
            dsc::LineBuffer line(512);
            dsc::LineBufferInputs pins{};
            pins.cfg=&config;
            replay(std::cout,input,line,pins);
        } else if (name=="pixel") {
            dsc::PixelBuffer pixels(512);
            replay(std::cout,input,pixels,dsc::PixelBufferInputs{});
        } else if (name=="output") {
            dsc::OutputBuffer output(4096,24);
            replay(std::cout,input,output,dsc::OutputBufferInputs{});
        } else throw std::runtime_error("unknown module");
#endif
        if (!std::cout) throw std::runtime_error("stream output failure");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
