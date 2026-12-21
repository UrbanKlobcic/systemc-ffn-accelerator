#pragma once

#include "compute_die.hpp"
#include "link.hpp"
#include "sequencer.hpp"
#include <memory>
#include <optional>

enum class Schedule { A, B, C };

struct SocConfig {
    Schedule schedule = Schedule::A;
    std::size_t feature_tile_size = 128;
    std::size_t row_group_size = 128;
    std::size_t engines = 1;
    std::size_t tx_bytes_per_cycle = 32;
    std::size_t rx_bytes_per_cycle = 32;
    std::size_t z_slots = 2;
    int result_depth = 2;  // Per die egress class and per SoC receive queue.
    SramConfig sram;
    ComputeTiming compute;
    VectorTiming vector;
};

// One FFN token. Each instance has its own engine pool, links, vector unit and SRAM.
SC_MODULE(FfnSoc) {
private:
    const SocConfig config_;
    const std::size_t model_width_;  // x elements and Down output rows.
    const ProjectionLayout layout_;
    const std::size_t num_tiles_, num_groups_, output_address_;
    std::uint64_t next_id_;

public:
    SharedSram sram;
    DmaRouter dma;
    LinkDirection tx, rx;
    ComputeDie die;
    VectorUnit vector_unit;
    std::optional<Cycle> finished_cycle;
    std::optional<Cycle> z_store_barrier;

    SC_HAS_PROCESS(FfnSoc);
    FfnSoc(sc_core::sc_module_name name, SocConfig config, const std::vector<std::int8_t>& x,
           Matrix gate, Matrix up, Matrix down, CycleTrace* trace = nullptr);

    std::vector<std::int32_t> read_output() const;
    bool drained() const;

private:
    std::unique_ptr<ScheduleAGating> gating_a_;
    sc_core::sc_fifo<TilePacket> dma_activations_{"dma_activations", 1};
    sc_core::sc_fifo<TilePacket> projection_results_, projection_stores_;
    sc_core::sc_signal<std::size_t> routed_projections_{"routed_projections", 0};
    sc_core::sc_signal<std::size_t> routed_down_{"routed_down", 0};
    sc_core::sc_signal<std::size_t> stored_b_tiles_{"stored_b_tiles", 0};

    unsigned next_id();
    std::size_t tile_width(std::size_t first_feature) const;
    void issue_projections();
    void issue_down_commands();
    void transmit_activations();
    void store_b_tiles();
    void arbitrate_rx();
    void route_rx();
    void write_output();
};
