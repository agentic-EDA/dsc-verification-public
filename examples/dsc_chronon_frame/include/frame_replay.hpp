#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <stdexcept>
#include <vector>

namespace dsc_test {

struct FrameReplayDrive {
    bool rst_n;
    unsigned config;
    bool pps_ready, start_valid, pixel_valid;
    std::uint64_t pixel;
    bool out_ready, chunk_ready;
};

inline std::vector<FrameReplayDrive> frame_replay_drives(const std::filesystem::path& file) {
    std::ifstream stream(file);
    std::vector<FrameReplayDrive> drives;
    unsigned reset, config, pps, start, pixel_valid, out, chunk;
    std::uint64_t pixel;
    while (stream >> reset) {
        if (!(stream >> config >> pps >> start >> pixel_valid >> pixel >> out >> chunk) ||
            reset > 1 || config > 2 || pps > 1 || start > 1 || pixel_valid > 1 || out > 1 || chunk > 1)
            throw std::runtime_error("invalid frame replay stimulus");
        drives.push_back({bool(reset), config, bool(pps), bool(start), bool(pixel_valid), pixel,
                          bool(out), bool(chunk)});
    }
    if (!stream.eof() || drives.empty())
        throw std::runtime_error("empty or unreadable frame replay stimulus");
    return drives;
}

struct FrameReplayPorts {
    bool cfg_ready, start_ready, pixel_ready, pps_valid;
    unsigned pps_data;
    bool out_valid;
    unsigned out_keep;
    std::uint32_t out_data;
    bool chunk_valid;
    unsigned chunk_bytes;
    bool done, error;
    unsigned error_code;
};

inline void write_frame_replay_sample(std::ostream& out, unsigned cycle, const FrameReplayPorts& p) {
    out << cycle << ' ' << p.cfg_ready << ' ' << p.start_ready << ' ' << p.pixel_ready << ' '
        << p.pps_valid << ' ' << (p.pps_valid ? p.pps_data : 0) << ' '
        << p.out_valid << ' ' << (p.out_valid ? p.out_keep : 0) << ' '
        << (p.out_valid ? p.out_data : 0) << ' ' << p.chunk_valid << ' '
        << (p.chunk_valid ? p.chunk_bytes : 0) << ' ' << p.done << ' ' << p.error << ' '
        << (p.error ? p.error_code : 0) << '\n';
}

} // namespace dsc_test
