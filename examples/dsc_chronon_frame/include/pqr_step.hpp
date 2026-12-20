#pragma once

extern "C" {
#include "slang_abi.h"
void dsce_pred_quant_recon_active(const cfg_t *, const work_t *, work_t *);
}

namespace dsc {

enum class Phase { load, predict };

inline work_t step_pqr(Phase phase, const cfg_t& cfg, const work_t& request) {
    work_t result = request;
    if (phase == Phase::predict)
        dsce_pred_quant_recon_active(&cfg, &request, &result);
    return result;
}

} // namespace dsc
