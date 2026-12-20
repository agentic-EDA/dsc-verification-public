#include "slice_kernels.hpp"
#include <algorithm>
extern "C" {
void dsce_subc_rate(unsigned operation, const cfg_t*, const work_t*, work_t*);
}
namespace dsc {
work_t rate_control(unsigned operation, const cfg_t& c, const work_t& w) {
    work_t out{};
    dsce_subc_rate(operation, &c, &w, &out);
    return out;
}
}
