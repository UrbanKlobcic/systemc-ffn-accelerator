#pragma once

#include "protocol.hpp"
#include "timing.hpp"
#include <cstddef>
#include <ostream>
#include <cstdint>
#include <vector>

class CycleTrace;

struct GatePair {
    unsigned z_id{};
    TilePacket gate;
    TilePacket up;
};

inline std::ostream& operator<<(std::ostream& out, const GatePair& pair) {
    return out << "z_id=" << pair.z_id << " first_feature=" << pair.gate.first_feature;
}

struct VectorTiming {
    std::size_t lanes = 16;
    Cycle gate_startup_cycles = 2;
    Cycle add_startup_cycles = 1;
};

SC_MODULE(VectorUnit) {
    sc_core::sc_fifo<GatePair> gate_pairs{"gate_pairs", 1};
    sc_core::sc_fifo<TilePacket> z_tiles{"z_tiles", 1};
    sc_core::sc_fifo<TilePacket> down_partials{"down_partials", 2};
    sc_core::sc_signal<std::uint64_t> completed_gates{"completed_gates", 0};
    sc_core::sc_signal<std::uint64_t> completed_adds{"completed_adds", 0};

    SC_HAS_PROCESS(VectorUnit);
    VectorUnit(sc_core::sc_module_name name, VectorTiming timing = {},
               std::size_t num_output_rows = 0, int down_depth = 2, CycleTrace* trace = nullptr);

    const std::vector<std::int32_t>& sums() const { return sums_; }

private:
    const VectorTiming timing_;
    CycleTrace* trace_;
    std::vector<std::int32_t> sums_;

    Cycle lane_cycles(std::size_t count) const;
    void gate(const GatePair& pair);
    void add_down(const TilePacket& packet);
    void run();
};
