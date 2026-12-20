#pragma once

#include <stdexcept>
#include <string>

#ifdef DSC_MODULE_PROBES
#include "verilated_vpi.h"
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <vector>

class ModuleProbes {
public:
    ModuleProbes(const char* paths, const std::string& output) : out_(output) {
        std::ifstream manifest(paths);
        if (!manifest || !out_) throw std::runtime_error("unable to open module probe files");
        for (std::string label; manifest >> label;) {
            std::optional<unsigned> word;
            std::string path = label;
            if (const auto at = label.rfind('@'); at != std::string::npos) {
                const auto index = label.substr(at + 1);
                if (index.empty() || index.find_first_not_of("0123456789") != std::string::npos)
                    throw std::runtime_error("invalid packed-word selector: " + label);
                const auto value = std::stoul(index);
                if (value > 65535) throw std::runtime_error("packed-word selector too large: " + label);
                word = static_cast<unsigned>(value);
                path = label.substr(0, at);
            }
            vpiHandle handle = nullptr;
            for (const auto* prefix : {"TOP.", ""}) {
                std::string name = prefix + path;
                handle = vpi_handle_by_name(name.data(), nullptr);
                if (handle) break;
            }
            if (!handle) throw std::runtime_error("RTL probe not available: " + path);
            const int width = vpi_get(vpiSize, handle);
            if (width <= 0 || (word && *word >= (static_cast<unsigned>(width) + 31) / 32))
                throw std::runtime_error("unexpected width on RTL probe: " + label);
            probes_.push_back({handle, static_cast<unsigned>(width), word});
            out_ << ' ' << label;
        }
        out_ << '\n';
        if (probes_.empty()) throw std::runtime_error("module probe list is empty");
    }

    ~ModuleProbes() {
        for (const auto& probe : probes_) vpi_release_handle(probe.handle);
    }

    void sample(unsigned cycle) {
        out_ << cycle;
        for (const auto& probe : probes_) {
            s_vpi_value value{};
            value.format = vpiVectorVal;
            vpi_get_value(probe.handle, &value);
            std::uint64_t encoded{};
            if (probe.word) {
                encoded = value.value.vector[*probe.word].aval;
            } else if (probe.width <= 64) {
                encoded = value.value.vector[0].aval;
                if (probe.width > 32) encoded |= std::uint64_t{value.value.vector[1].aval} << 32;
            } else {
                // Wide packed ports are observed by fingerprint for equality checks.
                encoded = 14695981039346656037ull;
                for (unsigned index = 0; index < (probe.width + 31) / 32; ++index) {
                    encoded ^= value.value.vector[index].aval;
                    encoded *= 1099511628211ull;
                }
            }
            out_ << ' ' << encoded;
        }
        out_ << '\n';
    }

private:
    struct Probe { vpiHandle handle; unsigned width; std::optional<unsigned> word; };
    std::vector<Probe> probes_;
    std::ofstream out_;
};
#else
class ModuleProbes {
public:
    ModuleProbes(const char*, const std::string&) {
        throw std::runtime_error("rebuild the RTL executable with build_rtl.py --module-probes");
    }
    void sample(unsigned) {}
};
#endif
