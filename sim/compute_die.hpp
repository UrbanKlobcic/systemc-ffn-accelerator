#pragma once

#include "compute.hpp"
#include "ffn.hpp"
#include "protocol.hpp"
#include <optional>

class CycleTrace;

struct DieStats {
    std::size_t gate{}, up{}, down{}, slices{}, peak_z_slots{};
    std::optional<Cycle> first_down_start;
    Cycle last_projection_end{};
};

SC_MODULE(ComputeDie) {
    sc_core::sc_fifo_in<TilePacket> from_tx{"from_tx"};
    sc_core::sc_fifo_out<TilePacket> to_rx{"to_rx"};
    sc_core::sc_fifo<ComputeCommand> commands{"commands", 4};
    sc_core::sc_fifo<ComputeCommand> down_commands{"down_commands", 4};
    sc_core::sc_fifo<TilePacket> down_results;
    sc_core::sc_signal<bool> x_ready{"x_ready", false};
    sc_core::sc_signal<std::size_t> received_z_tiles{"received_z_tiles", 0};
    sc_core::sc_signal<std::size_t> retired_z_tiles{"retired_z_tiles", 0};

    SC_HAS_PROCESS(ComputeDie);
    ComputeDie(sc_core::sc_module_name name, Matrix gate, Matrix up,
               std::size_t engine_count = 1, ComputeTiming timing = {});
    ComputeDie(sc_core::sc_module_name name, Matrix gate, Matrix up, Matrix down,
               std::size_t engine_count = 1, ComputeTiming timing = {},
               std::size_t z_slots = 2, int result_depth = 2, CycleTrace* trace = nullptr);

    const DieStats& stats() const { return stats_; }

private:
    struct ZSlot {
        std::size_t first_feature{}, issued_rows{}, completed_rows{};
        std::vector<std::int8_t> values;
        unsigned packet_id{};
        Cycle arrival_cycle{};
    };

    const Matrix gate_, up_, down_;
    const ComputeTiming timing_;
    CycleTrace* trace_;
    std::vector<std::int8_t> retained_x_;
    sc_core::sc_vector<ComputeEngine> engines_{"engine"};
    std::vector<ZSlot> z_slots_;
    std::size_t resident_{}, received_{}, retired_{};
    DieStats stats_;

    void receive_inputs();
    ZSlot* find_z(std::size_t first_feature);
    void retain_z(TilePacket& packet);
    void run_engines();
    void check_projection(const ComputeCommand& cmd) const;
    void issue_down(const ComputeCommand& cmd, ZSlot& slot);
    void finish(const ComputeCompletion& done);
};
