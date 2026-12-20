#pragma once

#ifdef DSC_MODULE_PROBES
#include "slang_abi.h"
#include "verilated_vpi.h"

#include <array>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <map>
#include <stdexcept>
#include <string>

// Observe the live request and result at PQR's combinational boundary. A per-bin
// sample limit keeps full packed snapshots small even for large frames.
class PqrHistory {
public:
    explicit PqrHistory(const std::string& destination, bool extended = false)
        : trace_(destination), extended_(extended) {
        if (!trace_) throw std::runtime_error("cannot open PQR trace");
        for (unsigned lane = 0; lane < ports_.size(); ++lane) {
            const auto scope = "TOP.dsce_frame_top.encoders[" + std::to_string(lane) + "].u_core.u_pqr.";
            ports_[lane] = {open(scope + "enable", 1), open(scope + "cfg", 3392),
                            open(scope + "request", 31872), open(scope + "result", 31872),
                            open(scope + "prediction_datapath.c", 32), open(scope + "prediction_datapath.kind", 32),
                            open(scope + "prediction_datapath.bank", 32), open(scope + "prediction_datapath.predicted", 32)};
        }
    }

    ~PqrHistory() {
        for (const auto& port : ports_)
            for (const auto& signal : port) vpi_release_handle(signal.handle);
    }

    void sample(unsigned cycle) {
        static_assert(sizeof(work_t) * 8 == 31872);
        if (extended_ && samples_ >= 1536) return;
        for (unsigned lane = 0; lane < ports_.size(); ++lane) {
            const auto& port = ports_[lane];
            if (!read(port[0])[0].aval) continue;
            const auto* req = read(port[2]);
            const unsigned y = word(req, offsetof(work_t, y));
            const unsigned sample = word(req, offsetof(work_t, sample_index));
            const auto mode = y ? word(req, offsetof(work_t, m) + offsetof(window_t, pred_sel)) : 1;
            const unsigned line = y > 1 ? 2 + y % 2 : y;
            const unsigned qp = extended_ ? word(req, offsetof(work_t, qp)) : 0;
            const unsigned x_region = extended_ ? word(req, offsetof(work_t, x)) / 16 : 0;
            auto& count = counts_[{lane, mode, sample, line, qp, x_region}];
            if (count++ >= (extended_ ? 2 : 4)) continue;
            ++samples_;
            trace_ << std::dec << cycle << ' ' << lane;
            for (unsigned signal = 4; signal < port.size(); ++signal)
                trace_ << ' ' << read(port[signal])[0].aval;
            for (const unsigned signal : {2u, 1u, 3u}) {
                trace_ << ' ';
                hex(port[signal], read(port[signal]));
            }
            trace_ << '\n';
        }
    }

private:
    struct Signal { vpiHandle handle{}; unsigned words{}; };

    static Signal open(std::string path, unsigned bits) {
        auto handle = vpi_handle_by_name(path.data(), nullptr);
        if (!handle || static_cast<unsigned>(vpi_get(vpiSize, handle)) != bits)
            throw std::runtime_error("PQR probe width or path differs: " + path);
        return {handle, (bits + 31) / 32};
    }

    static const s_vpi_vecval* read(Signal signal) {
        s_vpi_value value{};
        value.format = vpiVectorVal;
        vpi_get_value(signal.handle, &value);
        return value.value.vector;
    }

    static unsigned word(const s_vpi_vecval* value, unsigned offset) {
        return value[(sizeof(work_t) - offset) / 4 - 1].aval;
    }

    void hex(Signal signal, const s_vpi_vecval* value) {
        for (unsigned i = signal.words; i > 0; --i)
            trace_ << std::hex << std::setfill('0') << std::setw(8) << value[i - 1].aval;
    }

    std::array<std::array<Signal, 8>, 2> ports_{};
    std::map<std::array<unsigned, 6>, unsigned> counts_;
    std::ofstream trace_;
    bool extended_;
    unsigned samples_ = 0;
};
#else
class PqrHistory {
public:
    explicit PqrHistory(const std::string&, bool = false) { throw std::runtime_error("PQR history requires --module-probes"); }
    void sample(unsigned) {}
};
#endif
