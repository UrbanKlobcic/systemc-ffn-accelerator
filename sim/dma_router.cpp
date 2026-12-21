#include "dma_router.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

void ProjectionLayout::validate_capacity(bool include_z) const {
    const auto bytes_per_feature = 2 * sizeof(std::int16_t) + (include_z ? sizeof(std::int8_t) : 0);
    if (gate_base > sram_capacity ||
        num_features > (sram_capacity - gate_base) / bytes_per_feature) {
        throw std::out_of_range("Activation arrays exceed SRAM capacity");
    }
}

std::size_t ProjectionLayout::tile_address(PacketKind kind, std::size_t first_feature,
                                           std::size_t feature_count) const {
    validate_capacity(kind == PacketKind::z);
    if (feature_count == 0 || first_feature >= num_features ||
        feature_count > num_features - first_feature) {
        throw std::out_of_range("Tile exceeds the feature range");
    }

    constexpr auto word = sizeof(std::int16_t);
    switch (kind) {
    case PacketKind::gate: return gate_base + word * first_feature;
    case PacketKind::up:   return gate_base + word * (num_features + first_feature);
    case PacketKind::z:    return gate_base + 2 * word * num_features + first_feature;
    default: throw std::invalid_argument("Expected a Gate, Up or z tile");
    }
}

SramRequest ProjectionLayout::z_write(const TilePacket& packet, std::size_t first_feature,
                                      std::size_t count) const {
    const auto* z = std::get_if<std::vector<std::int8_t>>(&packet.values);
    if (packet.kind != PacketKind::z || packet.first_feature != first_feature ||
        packet.first_row != 0 || !z || z->size() != count) {
        throw std::logic_error("Unexpected z tile from vector unit");
    }
    const auto address = tile_address(PacketKind::z, first_feature, count);
    return {packet.id, address, SramWrite{SramBytes(z->begin(), z->end())}};
}

DmaRouter::DmaRouter(sc_core::sc_module_name name, ProjectionLayout layout)
    : sc_core::sc_module(name), layout_(layout) {
    layout_.validate_capacity();
    SC_THREAD(run);
}

SramCompletion DmaRouter::access_sram(const SramRequest& request) {
    to_sram.write(request);
    auto reply = from_sram.read();

    if (!reply.matches(request)) {
        throw std::logic_error("Unexpected SRAM completion");
    }
    return reply;
}

void DmaRouter::read_to_tx(const SramToTxCommand& cmd) {
    if (cmd.kind != PacketKind::input_x && cmd.kind != PacketKind::z) {
        throw std::invalid_argument("Expected an x or z transfer");
    }
    if (cmd.num_bytes == 0 ||
        (cmd.kind == PacketKind::input_x && cmd.first_feature != 0)) {
        throw std::invalid_argument("Invalid activation transfer");
    }

    const auto reply = access_sram({cmd.id, cmd.byte_address, SramRead{cmd.num_bytes}});
    std::vector<std::int8_t> values(cmd.num_bytes);
    std::memcpy(values.data(), reply.read_data.data(), cmd.num_bytes);
    to_tx.write({cmd.id, cmd.kind, cmd.first_feature, 0, std::move(values)});
}

void DmaRouter::store_projection(const TilePacket& packet) {
    const auto* values = std::get_if<std::vector<std::int16_t>>(&packet.values);
    if ((packet.kind != PacketKind::gate && packet.kind != PacketKind::up) ||
        packet.first_row != 0 || !values || values->empty()) {
        throw std::invalid_argument("Expected a nonempty INT16 Gate or Up tile");
    }
    const auto address = layout_.tile_address(packet.kind, packet.first_feature, values->size());

    const auto payload_bytes = values->size() * sizeof(std::int16_t);
    SramBytes bytes;
    bytes.reserve(payload_bytes);
    for (const auto value : *values) {
        const auto bits = static_cast<std::uint16_t>(value);
        bytes.push_back(static_cast<std::uint8_t>(bits & 0xff));
        bytes.push_back(static_cast<std::uint8_t>(bits >> 8));
    }

    access_sram({packet.id, address, SramWrite{std::move(bytes)}});
    stored_tiles.write(stored_tiles.read() + 1);
    stored_projection_bytes.write(stored_projection_bytes.read() + payload_bytes);
}

void DmaRouter::run() {
    const bool has_rx = from_rx.size() != 0;
    sc_core::sc_event_or_list activity;
    activity |= tx_reads.data_written_event();
    activity |= to_tx.data_read_event();
    activity |= local_requests.data_written_event();
    activity |= local_completed.data_read_event();
    activity |= output_writes.data_written_event();
    activity |= output_completed.data_read_event();
    if (has_rx) {
        if (layout_.num_features == 0) {
            throw std::invalid_argument("Configure a projection layout for RX");
        }
        activity |= from_rx->data_written_event();
    }

    enum Client : std::size_t { rx_store, tx_read, local_access, output_write, num_clients };
    std::size_t next = rx_store;
    // Serve ready clients in round-robin order.
    for (;;) {
        const std::array<bool, num_clients> ready{
            has_rx && from_rx->num_available() > 0,
            tx_reads.num_available() > 0 && to_tx.num_free() > 0,
            local_requests.num_available() > 0 && local_completed.num_free() > 0,
            output_writes.num_available() > 0 && output_completed.num_free() > 0
        };
        if (std::find(ready.begin(), ready.end(), true) == ready.end()) {
            wait(activity);
            continue;
        }
        while (!ready[next]) {
            next = (next + 1) % num_clients;
        }

        if (next == rx_store) {
            store_projection(from_rx->read());
        } else if (next == tx_read) {
            read_to_tx(tx_reads.read());
        } else if (next == local_access) {
            local_completed.write(access_sram(local_requests.read()));
        } else {
            output_completed.write(access_sram(output_writes.read()));
        }
        next = (next + 1) % num_clients;
    }
}
