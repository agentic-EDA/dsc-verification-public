#pragma once

#include <filesystem>
#include <fstream>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace dsc_test {
inline std::uint64_t config_hash(const std::uint32_t* words, bool low_word_first) {
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned i = 0; i < 106; ++i) {
        hash ^= words[low_word_first ? 105 - i : i];
        hash *= 1099511628211ull;
    }
    return hash;
}

struct AdmissionDrive {
    unsigned config;
    bool pps_ready;
    bool start_valid;
};

struct ErrorDrive : AdmissionDrive {
    bool pixel_valid, out_ready, chunk_ready;
    std::uint64_t pixel;
};

inline std::vector<ErrorDrive> error_drives(const std::filesystem::path& file) {
    std::ifstream stream(file);
    std::vector<ErrorDrive> drives;
    unsigned config, pps_ready, start_valid, pixel_valid, out_ready, chunk_ready;
    std::uint64_t pixel;
    while (stream >> config) {
        if (!(stream >> pps_ready >> start_valid >> pixel_valid >> std::hex >> pixel >> std::dec
                     >> out_ready >> chunk_ready) || config > 2 || pps_ready > 1 || start_valid > 1
            || pixel_valid > 1 || out_ready > 1 || chunk_ready > 1)
            throw std::runtime_error("invalid frame error stimulus");
        drives.push_back({{config, bool(pps_ready), bool(start_valid)}, bool(pixel_valid),
                          bool(out_ready), bool(chunk_ready), pixel});
    }
    if (!stream.eof() || drives.empty()) throw std::runtime_error("empty or invalid frame error stimulus");
    return drives;
}

inline std::vector<AdmissionDrive> admission_drives(const std::filesystem::path& file) {
    std::ifstream stream(file);
    std::vector<AdmissionDrive> drives;
    unsigned config, pps_ready, start_valid;
    while (stream >> config) {
        if (!(stream >> pps_ready >> start_valid) || config > 2 || pps_ready > 1 || start_valid > 1)
            throw std::runtime_error("invalid admission stimulus");
        drives.push_back({config, bool(pps_ready), bool(start_valid)});
    }
    if (!stream.eof() || drives.empty()) throw std::runtime_error("empty or invalid admission stimulus");
    return drives;
}
}
