#include "sequencer.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

ScheduleAGating::ScheduleAGating(sc_core::sc_module_name name, ProjectionLayout layout,
                                 std::size_t feature_tile_size, unsigned first_id)
    : sc_core::sc_module(name), layout_(layout), feature_tile_size_(feature_tile_size),
      first_id_(first_id) {
    layout_.validate_capacity(true);
    if (layout_.num_features == 0 || feature_tile_size_ == 0) {
        throw std::invalid_argument("Gating needs a positive feature count and tile size");
    }
    num_tiles_ = 1 + (layout_.num_features - 1) / feature_tile_size_;
    // Reserve three consecutive IDs per tile for the Gate read, Up read and z result.
    const auto remaining_ids = std::numeric_limits<unsigned>::max() - first_id_;
    if (remaining_ids < 2 || num_tiles_ - 1 > (remaining_ids - 2) / 3) {
        throw std::out_of_range("Insufficient IDs for the gating phase");
    }
    SC_THREAD(run);
}

ScheduleAGating::Tile ScheduleAGating::tile_at(std::size_t index) const {
    const auto first = index * feature_tile_size_;
    const auto count = std::min(feature_tile_size_, layout_.num_features - first);
    const auto gate_id = first_id_ + 3 * static_cast<unsigned>(index);
    return {first, count, gate_id, gate_id + 1, gate_id + 2};
}

SramCompletion ScheduleAGating::access_sram(const SramRequest& request) {
    to_dma.write(request);
    auto reply = from_dma.read();
    if (!reply.matches(request)) {
        throw std::logic_error("Unexpected DMA reply to the gating sequencer");
    }
    return reply;
}

TilePacket ScheduleAGating::read_operand(PacketKind kind, unsigned id, const Tile& tile) {
    const auto address = layout_.tile_address(kind, tile.first_feature, tile.count);
    const auto reply = access_sram({id, address, SramRead{tile.count * sizeof(std::int16_t)}});

    std::vector<std::int16_t> values(tile.count);
    for (std::size_t i = 0; i < tile.count; ++i) {
        const auto low = reply.read_data[2 * i];
        const std::int32_t high = reply.read_data[2 * i + 1];
        const auto bits = low | (high << 8);
        const auto value = bits > std::numeric_limits<std::int16_t>::max() ? bits - 0x10000 : bits;
        values[i] = static_cast<std::int16_t>(value);
    }
    return {id, kind, tile.first_feature, 0, std::move(values)};
}

void ScheduleAGating::load_pair(const Tile& tile) {
    auto gate = read_operand(PacketKind::gate, tile.gate_id, tile);
    auto up = read_operand(PacketKind::up, tile.up_id, tile);
    to_vector.write({tile.z_id, std::move(gate), std::move(up)});
}

void ScheduleAGating::store_z(const Tile& tile) {
    const auto packet = from_vector.read();
    if (packet.id != tile.z_id) {
        throw std::logic_error("Unexpected z ID from vector unit");
    }
    access_sram(layout_.z_write(packet, tile.first_feature, tile.count));
}

void ScheduleAGating::run() {
    // Schedule A stores each Gate and Up feature once. Their read tiles can have a different width.
    const auto required_bytes = 2 * sizeof(std::int16_t) * layout_.num_features;
    while (projection_bytes.read() < required_bytes) {
        wait(projection_bytes.value_changed_event());
    }

    std::size_t issued = 0;
    std::size_t stored = 0;
    while (stored < num_tiles_) {
        if (from_vector.num_available() > 0) {
            store_z(tile_at(stored));
            stored_z_tiles.write(++stored);
        } else if (issued < num_tiles_ && to_vector.num_free() > 0) {
            load_pair(tile_at(issued));
            ++issued;
        } else {
            wait(from_vector.data_written_event() | to_vector.data_read_event());
        }
    }
}
