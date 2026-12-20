#include "slice_kernels.hpp"
#include <algorithm>
extern "C" {
bool dsce_subc_choose_mode(const cfg_t*, const work_t*);
void dsce_subc_commit_mode(const work_t*, work_t*);
}
namespace dsc {
bool choose_mode(const cfg_t& c, const work_t& w) {
    return dsce_subc_choose_mode(&c, &w);
}
work_t commit_mode(const work_t& w) {
    work_t out{};
    dsce_subc_commit_mode(&w, &out);
    return out;
}
}
