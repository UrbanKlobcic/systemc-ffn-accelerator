#pragma once

#include "soc.hpp"
#include "trace.hpp"
#include <array>
#include <memory>
#include <string_view>

struct ScheduleRun {
    Schedule policy;
    const char* name;
    const char* description;
    CycleTrace trace{};
    std::unique_ptr<FfnSoc> model{};
    bool passed{};
};

using Comparison = std::array<ScheduleRun, 3>;

void print_report(const Comparison& runs, const SocConfig& config, std::string_view fixture,
                  const std::vector<std::int8_t>& x, const FfnResult& reference, unsigned seed);
