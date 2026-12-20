#pragma once
#include "cfg_pps_api.hpp"
#include "core_bus.hpp"
#include "line_buffer_api.hpp"
#include "output_buffer_api.hpp"
#include "pixel_buffer_api.hpp"
#include "slice_kernels.hpp"
#include "reference_api.hpp"
#include "module_binding.hpp"

namespace dsc {
struct SliceKernels {
    Activity& frontend;
    Activity& history;
    Activity& pqr;
    Activity& flat;
    Activity& ich;
    Activity& entropy_init;
    Activity& decision;
    Activity& entropy_zero;
    std::array<Activity*, 3> entropy_remaining;
    Activity& mode;
    Activity& offset;
    Activity& rate;
};

class Slice {
public:
    Slice(ModuleBinding<CfgPps> config, ModuleBinding<PixelBuffer> pixels,
          ModuleBinding<LineBuffer> lines, ModuleBinding<BlockPrediction> bp,
          ModuleBinding<Mux> mux, ModuleBinding<OutputBuffer> output, SliceKernels kernels)
        : config_(config), pixels_(pixels), lines_(lines), bp_(bp), mux_(mux), output_(output),
          kernels_(kernels) {}
    CoreResponse observe() const;
    reference::Inputs tick(const CoreRequest&);
    void set_phase(reference::Outputs state) { position_ = state; }
    reference::Outputs phase() const { return position_; }
    const work_t& registers() const { return work_; }
    unsigned bytes_generated() const;
private:
    ModuleBinding<CfgPps> config_;
    ModuleBinding<PixelBuffer> pixels_;
    ModuleBinding<LineBuffer> lines_;
    ModuleBinding<BlockPrediction> bp_;
    ModuleBinding<Mux> mux_;
    ModuleBinding<OutputBuffer> output_;
    SliceKernels kernels_;
    reference::Outputs position_{};
    work_t work_{};
    Code code_{};
    state_t bp_state_{};
    bool bp_active_{};
    unsigned bp_x_{}, recon_count_{}, recon_index_{}, recon_base_{}, recon_row_{};
    int chunk_sum_{};
    Samples recon_{};
};
}
