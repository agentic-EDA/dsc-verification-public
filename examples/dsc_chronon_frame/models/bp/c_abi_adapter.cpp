#include "slice_kernels.hpp"
#include <algorithm>
extern "C" {
void dsce_subc_bp(bool rst_n, bool clear, bool clear_line, bool enable, uint8_t old_prediction, const cfg_t*, const work_t*, work_t*, uint8_t* decision, uint8_t* flags);
}
namespace dsc {
std::uint8_t BlockPrediction::prediction(unsigned group) const {
    return group < decisions_.size() ? decisions_[group] : 0;
}
bool BlockPrediction::valid(unsigned group) const {
    return group < valid_.size() && valid_[group];
}
work_t BlockPrediction::tick(bool rst_n, bool clear, bool clear_line, bool enable, const cfg_t& cfg, const work_t& req) {
    const auto group = static_cast<unsigned>(req.x / 3);
    work_t result{};
    uint8_t decision{}, flags{};
    dsce_subc_bp(rst_n, clear, clear_line, enable, prediction(group), &cfg, &req, &result, &decision, &flags);
    if (flags & 1u) std::fill(valid_.begin(), valid_.end(), false);
    if (flags & 2u) std::fill(decisions_.begin(), decisions_.end(), 0);
    if ((flags & 4u) && group < valid_.size()) valid_[group] = true;
    if ((flags & 8u) && group < decisions_.size()) decisions_[group] = decision;
    return result;
}
}
