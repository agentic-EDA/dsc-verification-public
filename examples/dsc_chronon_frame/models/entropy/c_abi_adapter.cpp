#include "slice_kernels.hpp"
#include <algorithm>
extern "C" {
void dsce_subc_entropy(bool enabled, bool initialize, bool ich_preferred, const cfg_t*, const work_t*, work_t*, unsigned __int128 bits[4], uint32_t lengths[4]);
}
namespace dsc {
Entropy entropy(bool enabled, bool initialize, bool ich_preferred, const cfg_t& c, const work_t& w) {
    Entropy out{};
    dsce_subc_entropy(enabled, initialize, ich_preferred, &c, &w, &out.work,
                     out.code.bits.data(), out.code.length.data());
    return out;
}
}
