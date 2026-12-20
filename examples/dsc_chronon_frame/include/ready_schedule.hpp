#pragma once

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <stdexcept>

namespace dsc_test {

struct ReadyWindow {
    unsigned period;
    unsigned start;
    unsigned blocked;

    bool ready(unsigned cycle) const {
        const auto position = cycle % period;
        return position < start || position >= start + blocked;
    }
};

struct StartProbe {
    unsigned start_at, configure_at;

    bool start_valid(unsigned cycle, const std::optional<unsigned>& accepted) const {
        return accepted ? cycle == *accepted + 2 : cycle >= start_at;
    }
};

struct ReadySchedule {
    ReadyWindow pps{11, 4, 1};
    ReadyWindow payload{17, 13, 4};
    ReadyWindow chunk{13, 8, 5};
    std::optional<StartProbe> start_probe;
    bool normal_probe{};

    static ReadySchedule load(const std::filesystem::path& path) {
        std::ifstream stream(path);
        ReadySchedule schedule;
        for (auto* window : {&schedule.pps, &schedule.payload, &schedule.chunk}) {
            if (!(stream >> window->period >> window->start >> window->blocked) ||
                !window->period || window->period > 1024 || window->start >= window->period ||
                window->blocked >= window->period || window->blocked > window->period - window->start)
                throw std::runtime_error("invalid ready schedule: " + path.string());
        }
        stream >> std::ws;
        if (!stream.eof()) {
            std::string kind;
            StartProbe probe{};
            if (!(stream >> kind))
                throw std::runtime_error("missing ready schedule probe: " + path.string());
            if (kind == "probe_normal") {
                schedule.normal_probe = true;
            } else if (kind == "probe_start" && (stream >> probe.start_at >> probe.configure_at)
                        && probe.start_at < probe.configure_at && probe.configure_at <= 1024) {
                schedule.start_probe = probe;
            } else {
                throw std::runtime_error("invalid ready schedule probe: " + path.string());
            }
            stream >> std::ws;
            if (!stream.eof()) throw std::runtime_error("unexpected ready schedule data: " + path.string());
        }
        return schedule;
    }
};

} // namespace dsc_test
