#pragma once

#include "chronon/Chronon.hpp"
#include "dsce_ctrl_abi.h"
#include "frame_peripherals.hpp"
#include "slice.hpp"

#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace dsc_chronon {
struct ModelParams : chronon::ParameterSet {
    chronon::Param<unsigned> max_width{this, "max_width", 0, "Maximum slice width"};
    chronon::Param<unsigned> max_height{this, "max_height", 0, "Maximum slice height"};
    chronon::Param<unsigned> max_frame_width{this, "max_frame_width", 0, "Maximum frame width"};
    chronon::Param<unsigned> max_band_height{this, "max_band_height", 0, "Maximum band height"};
    chronon::Param<unsigned> max_chunk_bytes{this, "max_chunk_bytes", 0, "Maximum chunk length"};
    chronon::Param<unsigned> output_capacity{this, "output_capacity", 0, "Maximum encoded slice capacity"};
    chronon::Param<unsigned> capacity{this, "capacity", 0, "Output FIFO capacity"};
};

struct ControllerParams : chronon::ParameterSet {
    chronon::Param<unsigned> reset_active{this, "reset_active", 0, "Reset input level"};
    chronon::Param<unsigned> phase_bits{this, "phase_bits", 0, "FSM register width"};
    chronon::Param<unsigned> group_base_bits{this, "group_base_bits", 0, "Group base register width"};
    chronon::Param<unsigned> row_bits{this, "row_bits", 0, "Row register width"};
    chronon::Param<unsigned> sample_index_bits{this, "sample_index_bits", 0, "Sample index register width"};
    chronon::Param<unsigned> reset_phase{this, "reset_phase", 0, "FSM reset value"};
    chronon::Param<unsigned> reset_group_base{this, "reset_group_base", 0, "Group base reset value"};
    chronon::Param<unsigned> reset_row{this, "reset_row", 0, "Row reset value"};
    chronon::Param<unsigned> reset_sample_index{this, "reset_sample_index", 0, "Sample index reset value"};
};

class HardwareUnit : public chronon::TickableUnit {
public:
    HardwareUnit() : TickableUnit("dsc") {}
    dsc::Activity activity;
};

enum class LogicKind { PixelFrontend, Ich, Pqr, Flatness, Entropy, ModeSelect, RateControl };

// Used by combinational leaves. Their functions run in the parent slice's
// hardware phase with the instance-specific bindings generated from Slang.
template<LogicKind Kind>
class CombinationalUnit final : public HardwareUnit {
public:
    using ParameterSet = chronon::ParameterSet;
    static constexpr auto unit_type_name = "DscCombinationalUnit";
    static constexpr auto unit_description = "DSC combinational leaf";
    explicit CombinationalUnit(const ParameterSet*) {}
    void tick() override {}
};

template<class Model>
class StatefulUnit final : public HardwareUnit {
public:
    using ParameterSet = ModelParams;
    static constexpr auto unit_type_name = "DscStatefulUnit";
    static constexpr auto unit_description = "DSC stateful leaf";
    explicit StatefulUnit(const ParameterSet* p) : model_(make(*p)) {}
    dsc::ModuleBinding<Model> binding() { return {model_, activity}; }

    // The parent samples and commits these leaves in their hardware phase.
    void tick() override {}

private:
    static Model make(const ParameterSet& p) {
        if constexpr (std::is_same_v<Model, dsc::CfgPps>)
            return Model(p.max_width, p.max_height, p.output_capacity);
        else if constexpr (std::is_same_v<Model, dsc::BandInput>)
            return Model(p.max_frame_width, p.max_band_height);
        else if constexpr (std::is_same_v<Model, dsc::FrameOutput>)
            return Model(p.max_band_height, p.max_chunk_bytes);
        else if constexpr (std::is_same_v<Model, dsc::OutputBuffer>)
            return Model(p.capacity, p.max_height);
        else if constexpr (std::is_same_v<Model, dsc::Mux>)
            return Model{};
        else
            return Model(p.max_width);
    }
    Model model_;
};

struct ControllerRequest {
    bool rst_n{};
    DscCtrlInputs pins{};
};

inline ControllerRequest controller_request(const reference::Inputs& p) {
    return {bool(p.rst_n), {
        bool(p.start), static_cast<int32_t>(p.width), static_cast<int32_t>(p.native_422),
        static_cast<int32_t>(p.native_420), static_cast<int32_t>(p.height), static_cast<int32_t>(p.vbr_enable),
        bool(p.line_full), bool(p.prediction_valid), bool(p.mux_push_ready), bool(p.mux_drained),
        bool(p.drain_complete), bool(p.output_drained), bool(p.fault),
    }};
}

struct SliceObservation {
    dsc::CoreResponse pins{};
    reference::Outputs position{};
    std::array<std::int64_t, 9> registers{};
    unsigned bytes_generated{};
    std::optional<reference::Inputs> applied_controller;
};

class FrameStimulus {
public:
    virtual ~FrameStimulus() = default;
    virtual dsc::FrameInputs drive(unsigned edge) const = 0;
    virtual bool capture(unsigned edge, const dsc::FrameInputs&, const dsc::FramePorts&,
                         const std::array<SliceObservation, 2>&) = 0;
};

// Native channels cross between two simulator phases for each hardware cycle.
// The even phase observes old registered values and evaluates the frame. The
// odd phase advances both slices and their controllers. Delay 1 crosses to the
// next simulator phase, rather than adding a new hardware register.
class ControllerUnit final : public HardwareUnit {
public:
    using ParameterSet = ControllerParams;
    static constexpr auto unit_type_name = "dsce_slice_ctrl";
    static constexpr auto unit_description = "DSC slice controller state update";
    explicit ControllerUnit(const ParameterSet* p)
        : params_(*p), phase_mask_(mask(p->phase_bits)), group_mask_(mask(p->group_base_bits)),
          row_mask_(mask(p->row_bits)), sample_mask_(mask(p->sample_index_bits)) {}

    chronon::InPort<std::optional<ControllerRequest>> request{this, "request", chronon::QueueDepth{2}};
    chronon::OutPort<std::optional<DscCtrlState>> state{this, "state", chronon::SendRate{1}};

    void tick() override {
        if (localCycle() % 2 == 0) return;
        const auto input = require(request);
        if (!input) {
            send(state, std::optional<DscCtrlState>{});
            return;
        }
        DscCtrlState next{};
        if (input->rst_n == bool(params_.reset_active.value())) {
            next = {static_cast<uint8_t>(params_.reset_phase.value()),
                    static_cast<uint16_t>(params_.reset_group_base.value()),
                    static_cast<uint16_t>(params_.reset_row.value()),
                    static_cast<uint8_t>(params_.reset_sample_index.value())};
        } else {
            dsce_ctrl_next(&input->pins, &current_, &next);
        }
        next.phase &= phase_mask_;
        next.group_base &= group_mask_;
        next.row &= row_mask_;
        next.sample_index &= sample_mask_;
        send(state, std::optional{next});
        current_ = next;
        activity.record();
    }

    template<class T>
    static T require(chronon::InPort<T>& port) {
        const auto input = port.tryReceive();
        if (!input) throw std::runtime_error("missing DSC input in the scheduled phase");
        return *input;
    }
    template<class T>
    static void send(chronon::OutPort<T>& port, const T& value) {
        if (!port.send(value)) throw std::runtime_error("unexpected DSC channel backpressure");
    }

private:
    static unsigned mask(unsigned bits) {
        if (!bits || bits > 16) throw std::invalid_argument("invalid DSC controller register width");
        return (1u << bits) - 1;
    }
    const ParameterSet& params_;
    unsigned phase_mask_, group_mask_, row_mask_, sample_mask_;
    DscCtrlState current_{};
};

class SliceUnit final : public HardwareUnit {
public:
    using ParameterSet = chronon::ParameterSet;
    static constexpr auto unit_type_name = "dsce_top";
    static constexpr auto unit_description = "DSC slice data path and child models";
    explicit SliceUnit(const ParameterSet*) {}

    chronon::InPort<std::optional<dsc::CoreRequest>> request{this, "request", chronon::QueueDepth{2}};
    chronon::OutPort<std::optional<SliceObservation>> response{this, "response", chronon::SendRate{1}};
    chronon::OutPort<std::optional<ControllerRequest>> ctrl_request{this, "ctrl_request", chronon::SendRate{1}};
    chronon::InPort<std::optional<DscCtrlState>> ctrl_state{this, "ctrl_state", chronon::QueueDepth{2}};
    std::unique_ptr<dsc::Slice> model;

    void tick() override {
        if (localCycle() % 2 == 0) {
            if (localCycle() != 0) {
                const auto state = ControllerUnit::require(ctrl_state);
                if (!state) {
                    ControllerUnit::send(response, std::optional<SliceObservation>{});
                    return;
                }
                model->set_phase({state->phase, state->group_base, state->row, state->sample_index});
            }
            const auto pins = model->observe();
            const auto& regs = model->registers().s;
            ControllerUnit::send(response, std::optional{SliceObservation{pins, model->phase(),
                {regs.groupCount, regs.primaryQp, regs.prevQp, regs.bufferFullness, regs.numBits,
                 regs.chunkCount, regs.stQp, regs.ichSelected, regs.errorOccurred},
                model->bytes_generated(), applied_controller_}});
        } else {
            const auto pins = ControllerUnit::require(request);
            if (!pins) {
                ControllerUnit::send(ctrl_request, std::optional<ControllerRequest>{});
                return;
            }
            applied_controller_ = model->tick(*pins);
            ControllerUnit::send(ctrl_request, std::optional{controller_request(*applied_controller_)});
            activity.record();
        }
    }

private:
    std::optional<reference::Inputs> applied_controller_;
};

class FrameUnit final : public HardwareUnit {
public:
    using ParameterSet = ModelParams;
    static constexpr auto unit_type_name = "dsce_frame_top";
    static constexpr auto unit_description = "DSC frame scheduler and external ports";
    explicit FrameUnit(const ParameterSet* p) : geometry(*p) {}

    chronon::OutPort<std::optional<dsc::CoreRequest>> request0{this, "request0", chronon::SendRate{1}};
    chronon::OutPort<std::optional<dsc::CoreRequest>> request1{this, "request1", chronon::SendRate{1}};
    chronon::InPort<std::optional<SliceObservation>> response0{this, "response0", chronon::QueueDepth{2}};
    chronon::InPort<std::optional<SliceObservation>> response1{this, "response1", chronon::QueueDepth{2}};
    const ParameterSet& geometry;
    std::unique_ptr<dsc::FramePeripherals> model;
    FrameStimulus* stimulus{};
    bool done{};

    void tick() override {
        if (localCycle() % 2 != 0) return;
        const auto first = ControllerUnit::require(response0);
        const auto second = ControllerUnit::require(response1);
        if (done) {
            // Finish this scheduler batch without extra hardware edges. Empty
            // messages preserve the channels' phase and unblock their readers.
            ControllerUnit::send(request0, std::optional<dsc::CoreRequest>{});
            ControllerUnit::send(request1, std::optional<dsc::CoreRequest>{});
            return;
        }
        if (!first || !second) throw std::runtime_error("missing active DSC slice state");
        const auto edge = static_cast<unsigned>(activity.calls);
        auto inputs = stimulus->drive(edge);
        inputs.core = {first->pins, second->pins};
        const auto ports = model->advance(inputs);
        ControllerUnit::send(request0, std::optional{ports.requests[0]});
        ControllerUnit::send(request1, std::optional{ports.requests[1]});
        done = stimulus->capture(edge, inputs, ports, {*first, *second});
        activity.record();
    }
};

using UnitMap = decltype(chronon::SimulationBuilder::Result::unit_map);

template<class Unit>
Unit& unit(const UnitMap& units, const char* name) {
    return dynamic_cast<Unit&>(*units.at(name));
}

template<class Model>
dsc::ModuleBinding<Model> stateful(const UnitMap& units, const char* name) {
    return unit<StatefulUnit<Model>>(units, name).binding();
}

template<LogicKind Kind>
dsc::Activity& logic(const UnitMap& units, const char* name) {
    return unit<CombinationalUnit<Kind>>(units, name).activity;
}
}
