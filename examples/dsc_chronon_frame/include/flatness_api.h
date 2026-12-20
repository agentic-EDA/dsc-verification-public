#pragma once
#include "slang_abi.h"

#ifdef __cplusplus
extern "C" {
#endif
void flatness_step(bool enabled, const cfg_t* cfg, const work_t* request, work_t* result);
#ifdef __cplusplus
}
#endif
