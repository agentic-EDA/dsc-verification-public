#pragma once
#include "bindings.hpp"
#include "../verification/controller_io.hpp"
#include <fstream>
#include <stdexcept>
#include <vector>

namespace dsc_chronon {

class ControllerReplayUnit final : public HardwareUnit {
public:
    using ParameterSet = chronon::ParameterSet;
    static constexpr auto unit_type_name = "dsc_controller_replay";
    static constexpr auto unit_description = "Drive registered controller inputs and record post-edge state";
    explicit ControllerReplayUnit(const ParameterSet*) {}

    chronon::OutPort<std::optional<ControllerRequest>> request{this, "request", chronon::SendRate{1}};
    chronon::InPort<std::optional<DscCtrlState>> state{this, "state", chronon::QueueDepth{2}};
    std::vector<reference::Inputs> inputs;
    std::vector<DscCtrlState> observed;

    void tick() override {
        const auto cycle = localCycle();
        if (cycle % 2) {
            ControllerUnit::send(request, std::optional{controller_request(inputs.at(cycle / 2))});
        } else if (cycle > 0) {
            const auto next = ControllerUnit::require(state);
            if (!next) throw std::runtime_error("controller omitted the sampled state");
            observed.push_back(*next);
        }
    }
};

inline int replay_controller(const char* config, const char* stimulus) {
    register_units();
    chronon::FactoryRegistry::instance().registerFactory<ControllerReplayUnit>(
        "dsc_controller_replay", ControllerReplayUnit::unit_description);
    auto run = chronon::SimulationBuilder().buildFromYAML(config);
    auto& driver = unit<ControllerReplayUnit>(run.unit_map, "driver");
    std::ifstream input(stimulus);
    reference::Inputs pins;
    while (input >> std::ws && input.peek() != std::char_traits<char>::eof()) {
        if (!read_inputs(input, pins))
            throw std::runtime_error("invalid controller stimulus");
        driver.inputs.push_back(pins);
    }
    if (driver.inputs.empty()) throw std::runtime_error("no controller stimulus");
    run.simulation->initialize();
    const auto ticks = 2 * driver.inputs.size() + 1;
    if (run.simulation->run(ticks) != ticks || driver.observed.size() != driver.inputs.size())
        throw std::runtime_error("controller replay did not emit one row per edge");
    run.simulation->finalize();
    for (const auto& out : driver.observed)
        print_outputs({out.phase, out.group_base, out.row, out.sample_index});
    return 0;
}

}
