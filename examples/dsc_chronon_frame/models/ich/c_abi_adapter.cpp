#include "slice_kernels.hpp"
#include <algorithm>
extern "C" {
void dsce_subc_ich(bool enabled, bool query, const cfg_t*, const work_t*, work_t*);
}
namespace dsc {
work_t ich(bool enabled, bool query, const cfg_t& c, const work_t& w) {
    work_t out{};
    dsce_subc_ich(enabled, query, &c, &w, &out);
    return out;
}
}
