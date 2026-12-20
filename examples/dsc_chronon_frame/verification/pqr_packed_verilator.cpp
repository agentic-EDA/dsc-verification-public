#include "Vdsce_pred_quant_recon.h"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

template<std::size_t Words>
void drive(VlWide<Words>& port, const std::string& text) {
    if (text.empty() || text.size() > Words * 8) throw std::runtime_error("invalid packed input length");
    std::fill_n(port.data(), Words, 0);
    std::size_t end = text.size();
    for (std::size_t word = 0; end; ++word) {
        const auto size = std::min<std::size_t>(8, end);
        std::size_t processed{};
        const auto value = std::stoul(text.substr(end - size, size), &processed, 16);
        if (processed != size) throw std::runtime_error("invalid packed hex");
        port[word] = value;
        end -= size;
    }
}

int main() {
    try {
        Vdsce_pred_quant_recon design;
        unsigned enable;
        std::string config, request;
        while (std::cin >> enable) {
            if (enable > 1 || !(std::cin >> config >> request)) return 2;
            drive(design.cfg, config);
            drive(design.request, request);
            design.enable = enable;
            design.eval();
            for (std::size_t i = design.result.size(); i > 0; --i)
                std::cout << std::hex << std::setw(8) << std::setfill('0') << design.result[i - 1];
            std::cout << '\n';
        }
        design.final();
        return std::cin.eof() ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
