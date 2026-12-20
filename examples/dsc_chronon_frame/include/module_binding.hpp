#pragma once

#include <cstdint>
#include <utility>

namespace dsc {
struct Activity {
    std::uint64_t calls{};
    void record() { ++calls; }

    template<class Function, class... Args>
    decltype(auto) invoke(Function function, Args&&... args) {
        record();
        return function(std::forward<Args>(args)...);
    }
};

template<class Model>
struct ModuleBinding {
    Model& model;
    Activity& activity;

    Model* operator->() const {
        activity.record();
        return &model;
    }
};
}
