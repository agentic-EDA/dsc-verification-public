#pragma once
#include <cstdint>
#include <memory>
#include <vector>
namespace reference {
struct Inputs {
std::uint64_t rst_n=0;
std::uint64_t start=0;
std::uint64_t line_full=0;
std::uint64_t prediction_valid=0;
std::uint64_t mux_push_ready=0;
std::uint64_t mux_drained=0;
std::uint64_t drain_complete=0;
std::uint64_t output_drained=0;
std::uint64_t fault=0;
std::uint64_t width=0;
std::uint64_t height=0;
std::uint64_t native_422=0;
std::uint64_t native_420=0;
std::uint64_t vbr_enable=0;
};
struct Outputs {
std::uint64_t phase=0;
std::uint64_t group_base=0;
std::uint64_t row=0;
std::uint64_t sample_index=0;
};
struct Visit { std::uint32_t row=0,group_base=0,sample_index=0; };
class Cycle {public:virtual ~Cycle()=default;virtual void drive(const Inputs&)=0;
virtual Outputs observe()const=0;virtual void rise()=0;virtual void fall()=0;};
std::unique_ptr<Cycle> make_cycle();
std::vector<Visit> schedule(const Inputs&);
std::uint32_t effective_width(std::uint32_t,std::uint32_t,std::uint32_t);
}
