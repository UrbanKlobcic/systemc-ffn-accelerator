#pragma once

#include "protocol.hpp"
#include "timing.hpp"

class CycleTrace;

SC_MODULE(LinkDirection) {
    sc_core::sc_fifo<TilePacket> requests{"requests", 2};
    sc_core::sc_fifo<TilePacket> delivered{"delivered", 1};

    SC_HAS_PROCESS(LinkDirection);
    static constexpr Cycle default_startup_cycles = 2;
    LinkDirection(sc_core::sc_module_name name, std::size_t bytes_per_cycle,
                  Cycle startup_cycles = default_startup_cycles, CycleTrace* trace = nullptr);

    std::uint64_t bytes_transferred() const { return bytes_; }
    std::uint64_t packets_transferred() const { return packets_; }

private:
    const std::size_t bytes_per_cycle_;
    const Cycle startup_cycles_;
    CycleTrace* trace_;
    std::uint64_t bytes_{}, packets_{};
    void run();
};
