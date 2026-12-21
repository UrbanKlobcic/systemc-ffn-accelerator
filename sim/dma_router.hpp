#pragma once

#include "protocol.hpp"
#include "sram.hpp"
#include <cstddef>
#include <ostream>

struct SramToTxCommand {
    unsigned id{};
    PacketKind kind{PacketKind::input_x};
    std::size_t byte_address{};
    std::size_t num_bytes{};
    std::size_t first_feature{};
};

inline std::ostream& operator<<(std::ostream& out, const SramToTxCommand& c) {
    return out << "id=" << c.id << " address=" << c.byte_address
               << " bytes=" << c.num_bytes;
}

struct ProjectionLayout {
    std::size_t gate_base{};
    std::size_t num_features{};
    std::size_t sram_capacity{};

    void validate_capacity(bool include_z = false) const;
    std::size_t tile_address(PacketKind kind, std::size_t first_feature,
                             std::size_t feature_count) const;
    SramRequest z_write(const TilePacket& packet, std::size_t first_feature,
                        std::size_t count) const;
};

SC_MODULE(DmaRouter) {
    sc_core::sc_fifo<SramToTxCommand> tx_reads{"tx_reads", 2};
    sc_core::sc_fifo<SramRequest> local_requests{"local_requests", 1};
    sc_core::sc_fifo<SramCompletion> local_completed{"local_completed", 1};
    sc_core::sc_fifo<SramRequest> output_writes{"output_writes", 1};
    sc_core::sc_fifo<SramCompletion> output_completed{"output_completed", 1};
    sc_core::sc_fifo_out<SramRequest> to_sram{"to_sram"};
    sc_core::sc_fifo_in<SramCompletion> from_sram{"from_sram"};
    sc_core::sc_fifo_out<TilePacket> to_tx{"to_tx"};

    sc_core::sc_port<sc_core::sc_fifo_in_if<TilePacket>, 1, sc_core::SC_ZERO_OR_MORE_BOUND> from_rx{"from_rx"};
    sc_core::sc_signal<std::uint64_t> stored_tiles{"stored_tiles", 0};
    sc_core::sc_signal<std::uint64_t> stored_projection_bytes{"stored_projection_bytes", 0};

    SC_HAS_PROCESS(DmaRouter);
    DmaRouter(sc_core::sc_module_name name, ProjectionLayout layout = {});

private:
    const ProjectionLayout layout_;
    SramCompletion access_sram(const SramRequest& request);
    void read_to_tx(const SramToTxCommand& cmd);
    void store_projection(const TilePacket& packet);
    void run();
};
