#pragma once

#include "dma_router.hpp"
#include "vector_unit.hpp"

// Schedule A's gating phase for one token.
SC_MODULE(ScheduleAGating) {
    sc_core::sc_in<std::uint64_t> projection_bytes{"projection_bytes"};
    sc_core::sc_fifo_out<SramRequest> to_dma{"to_dma"};
    sc_core::sc_fifo_in<SramCompletion> from_dma{"from_dma"};
    sc_core::sc_fifo_out<GatePair> to_vector{"to_vector"};
    sc_core::sc_fifo_in<TilePacket> from_vector{"from_vector"};
    sc_core::sc_signal<std::uint64_t> stored_z_tiles{"stored_z_tiles", 0};

    SC_HAS_PROCESS(ScheduleAGating);
    ScheduleAGating(sc_core::sc_module_name name, ProjectionLayout layout,
                    std::size_t feature_tile_size, unsigned first_id);

private:
    struct Tile {
        std::size_t first_feature, count;
        unsigned gate_id, up_id, z_id;
    };

    const ProjectionLayout layout_;
    const std::size_t feature_tile_size_;
    const unsigned first_id_;
    std::size_t num_tiles_;

    Tile tile_at(std::size_t index) const;
    SramCompletion access_sram(const SramRequest& request);
    TilePacket read_operand(PacketKind kind, unsigned id, const Tile& tile);
    void load_pair(const Tile& tile);
    void store_z(const Tile& tile);
    void run();
};
