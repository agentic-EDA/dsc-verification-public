#include "frame_peripherals.hpp"

#include <algorithm>

namespace dsc {

bool FramePeripherals::geometry_legal(const cfg_t& c) const {
    return c.slice_height > 0 && c.pic_width > 0
        && static_cast<unsigned>(c.pic_width) <= max_frame_width_
        && c.pic_width == 4LL * c.slice_width
        && static_cast<unsigned>(c.slice_height) <= max_band_height_
        && c.pic_height % c.slice_height == 0
        && c.chunk_size <= static_cast<long long>(max_chunk_bytes_);
}

FramePorts FramePeripherals::advance(const FrameInputs& pins) {
    // Observe scheduler with current (old) state to derive frame_active before
    // feeding configuration and band-input children.
    const auto old_schedule = scheduler_.observe({});

    const CfgPpsInputs config{pins.rst_n, !old_schedule.frame_active, pins.cfg_valid,
                             pins.pps_ready, pins.config};
    const auto config_out = config_->observe(config);
    const auto& c = config_out.cfg;
    const bool packed_chroma = c.native_422 != 0 || c.native_420 != 0;
    const auto frame_width = static_cast<std::uint16_t>(c.pic_width >> packed_chroma);
    const auto slice_width = static_cast<std::uint16_t>(c.slice_width >> packed_chroma);
    const auto frame_height = static_cast<std::uint16_t>(c.pic_height);
    const auto slice_height = static_cast<std::uint16_t>(c.slice_height);

    BandInputs input{};
    input.rst_n = pins.rst_n;
    input.frame_width = frame_width;
    input.frame_height = frame_height;
    input.band_height = slice_height;
    input.in_data = pins.pixel;
    const auto banks = input_->observe(input);

    FrameOutputInputs output{};
    output.rst_n = pins.rst_n;
    output.frame_height = frame_height;
    output.slice_height = slice_height;
    output.out_ready = pins.out_ready;
    output.chunk_ready = pins.chunk_ready;
    const auto draining = output_->observe(output);
    const bool error = config_out.fault || geometry_fault_ || old_schedule.fault || draining.fault
        || pins.core[0].error || pins.core[1].error;
    const bool start_ready = !old_schedule.frame_active && config_out.configured
        && !config_out.pps_valid && !error;
    const bool start = pins.start_valid && start_ready;
    input.clear = start;
    output.clear = start;

    FrameScheduleInputs schedule{};
    schedule.rst_n = pins.rst_n;
    schedule.start_accepted = start;
    schedule.frame_done = draining.frame_done;
    schedule.output_fault = draining.fault;
    schedule.frame_width = frame_width;
    schedule.slice_width = slice_width;
    schedule.frame_height = frame_height;
    schedule.slice_height = slice_height;
    schedule.input_full = banks.full;
    schedule.input_index = banks.index;
    schedule.input_y = banks.y;
    schedule.output_ready = draining.band_ready;

    for (unsigned lane = 0; lane < pins.core.size(); ++lane) {
        const auto& core = pins.core[lane];
        schedule.core_cfg_ready[lane] = core.config_ready;
        schedule.core_start_ready[lane] = core.start_ready;
        schedule.core_pixel_ready[lane] = core.pixel_ready;
        schedule.core_done[lane] = core.done;
        schedule.core_chunk_valid[lane] = core.chunk_valid;
        schedule.core_error[lane] = core.error;
    }
    const auto control = scheduler_.observe(schedule);

    const bool pixel_ready = control.frame_active && !error && banks.in_ready;
    input.in_valid = pixel_ready && pins.pixel_valid;
    input.release_valid = control.release_band;
    input.release_bank = control.active_bank;
    input.read_valid = control.read_valid;
    input.read_address = control.address;
    input.read_bank.fill(control.active_bank);

    output.begin_band = control.begin_band;
    output.begin_bank = control.active_bank;
    output.begin_index = control.index;
    output.begin_y = control.y;
    output.seal_band = control.seal_band;
    output.seal_bank = control.active_bank;
    for (unsigned lane = 0; lane < pins.core.size(); ++lane) {
        const auto& core = pins.core[lane];
        output.write_valid[lane] = core.out_valid;
        output.write_bank[lane] = control.active_bank;
        output.write_half[lane] = control.half;
        output.write_data[lane] = core.out_data;
        output.chunk_write[lane] = core.chunk_valid;
        output.chunk_index[lane] = control.chunk_index[lane];
        output.chunk_size[lane] = core.chunk_bytes;
    }

    FramePorts ports{input_->observe(input), output_->observe(output), control, pixel_ready,
                     config_out.cfg_ready, config_out.pps_valid, start_ready, error,
                     config_out.pps_data};
    ports.error_code = config_out.fault || geometry_fault_ ? 1 : draining.fault ? 4 :
        pins.core[0].error ? static_cast<std::uint8_t>(16 + pins.core[0].error_code) :
        pins.core[1].error ? static_cast<std::uint8_t>(32 + pins.core[1].error_code) :
        control.fault ? 63 : 0;
    ports.configured = config_out.configured;
    ports.fault_sources = {config_out.fault, geometry_fault_, draining.fault, old_schedule.fault,
                           pins.core[0].error, pins.core[1].error};
    ports.retained_config = c;
    ports.peak = peak_;
    ports.serializer = output_->observe_serializer();
    ports.band_state = input_->observation();
    ports.pps_index = config_->byte_index();
    ports.internal_frame_width = frame_width;
    ports.internal_slice_width = slice_width;
    if (!pins.rst_n || start) peak_.fill(0);
    for (unsigned lane = 0; lane < pins.core.size(); ++lane) {
        const unsigned column = (control.half ? 2 : 0) + lane;
        auto& request = ports.requests[lane];
        request.rst_n = pins.rst_n;
        request.cfg_valid = control.cfg_valid[lane];
        request.start = control.start_valid[lane];
        request.pixel_valid = control.read_valid[lane];
        request.pixel = ports.band.read_data[lane];
        request.out_ready = ports.output.write_ready[lane];
        request.chunk_ready = true;
        request.pps_ready = true;
        request.config = c;
        request.config.xstart = static_cast<int32_t>(column * static_cast<unsigned>(c.slice_width));
        request.config.ystart = static_cast<int32_t>(control.y);
        auto& response = ports.slice_ports[lane];
        response = pins.core[lane];
        response.recon_x = static_cast<std::uint16_t>(
            static_cast<unsigned>(response.recon_x) + column * static_cast<unsigned>(slice_width));
        response.recon_y = static_cast<std::uint16_t>(
            static_cast<unsigned>(response.recon_y) + static_cast<unsigned>(control.y));
        if (pins.rst_n && !start && control.frame_active
            && control.core[lane] == CorePhase::run && response.done)
            peak_[lane] = std::max(peak_[lane], response.peak);
    }

    input_->tick(input);
    output_->tick(output);
    scheduler_.tick(schedule);
    config_->tick(config);

    if (!pins.rst_n)
        geometry_fault_ = false;
    else if (pins.cfg_valid && config_out.cfg_ready)
        geometry_fault_ = !geometry_legal(pins.config);

    return ports;
}

}  // namespace dsc
