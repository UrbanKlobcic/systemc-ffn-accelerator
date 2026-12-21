#pragma once

#include <systemc>
#include <cstdint>

using Cycle = std::uint64_t;
inline constexpr int clock_period = 10;  // Nanoseconds per cycle.

inline sc_core::sc_time cycles_to_time(Cycle cycles) {
    return sc_core::sc_time(clock_period * cycles, sc_core::SC_NS);
}

inline void wait_cycles(Cycle cycles) {
    if (cycles != 0) {
        sc_core::wait(cycles_to_time(cycles));
    }
}

inline Cycle current_cycle() {
    return sc_core::sc_time_stamp().value() / cycles_to_time(1).value();
}
