#include "soc.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
template <typename Counter>
void wait_for_count(const sc_core::sc_signal<Counter>& counter, std::size_t target) {
    while (counter.read() < target) {
        sc_core::wait(counter.value_changed_event());
    }
}
} // namespace

void FfnSoc::issue_projections() {
    const auto issue = [this](ComputeOp op, std::size_t first) {
        die.commands.write({next_id(), op, first, 0, tile_width(first), model_width_});
    };
    if (config_.schedule == Schedule::A) {
        for (auto op : {ComputeOp::gate, ComputeOp::up}) {
            for (std::size_t first = 0; first < layout_.num_features; first += tile_width(first)) {
                issue(op, first);
            }
        }
        return;
    }

    // One admitted pair owns both receive slots until its z is safely staged.
    for (std::size_t tile = 0; tile < num_tiles_; ++tile) {
        const auto first = tile * config_.feature_tile_size;
        issue(ComputeOp::gate, first);
        issue(ComputeOp::up, first);
        if (config_.schedule == Schedule::B) {
            wait_for_count(stored_b_tiles_, tile + 1);
        } else {
            wait_for_count(vector_unit.completed_gates, tile + 1);
        }
    }
}

void FfnSoc::store_b_tiles() {
    for (std::size_t tile = 0; tile < num_tiles_; ++tile) {
        const auto first = tile * config_.feature_tile_size;
        const auto request = layout_.z_write(vector_unit.z_tiles.read(), first, tile_width(first));
        dma.local_requests.write(request);
        if (!dma.local_completed.read().matches(request)) {
            throw std::logic_error("Unexpected DMA reply to z write");
        }
        stored_b_tiles_.write(tile + 1);
    }
}

void FfnSoc::transmit_activations() {
    dma.tx_reads.write({next_id(), PacketKind::input_x, 0, model_width_, 0});
    tx.requests.write(dma_activations_.read());

    if (config_.schedule == Schedule::A) {
        wait_for_count(gating_a_->stored_z_tiles, num_tiles_);
    } else if (config_.schedule == Schedule::B) {
        wait_for_count(stored_b_tiles_, num_tiles_);
    }
    if (config_.schedule != Schedule::C) {
        z_store_barrier = current_cycle();
    }

    for (std::size_t tile = 0; tile < num_tiles_; ++tile) {
        // Count z packets in flight as well as resident z. Only this worker launches TX.
        while (tile - die.retired_z_tiles.read() >= config_.z_slots || !tx.requests.num_free()) {
            wait(die.retired_z_tiles.value_changed_event() | tx.requests.data_read_event());
        }
        const auto first = tile * config_.feature_tile_size;
        const auto count = tile_width(first);
        if (config_.schedule == Schedule::C) {
            auto packet = vector_unit.z_tiles.read();
            if (packet.kind != PacketKind::z || packet.first_feature != first ||
                packet.first_row != 0 || !std::holds_alternative<std::vector<std::int8_t>>(packet.values) ||
                packet.payload_bytes() != count) {
                throw std::logic_error("Unexpected streamed z tile");
            }
            tx.requests.write(packet);
        } else {
            const auto address = layout_.tile_address(PacketKind::z, first, count);
            dma.tx_reads.write({next_id(), PacketKind::z, address, count, first});
            tx.requests.write(dma_activations_.read());
        }
    }
}

void FfnSoc::issue_down_commands() {
    for (std::size_t tile = 0; tile < num_tiles_; ++tile) {
        wait_for_count(die.received_z_tiles, tile + 1);
        const auto first = tile * config_.feature_tile_size;
        for (std::size_t row = 0; row < model_width_;) {
            const auto rows = std::min(config_.row_group_size, model_width_ - row);
            die.down_commands.write({next_id(), ComputeOp::down, row, first, rows, tile_width(first)});
            row += rows;
        }
    }
}

void FfnSoc::write_output() {
    wait_for_count(vector_unit.completed_adds, num_tiles_ * num_groups_);
    SramBytes bytes;
    bytes.reserve(vector_unit.sums().size() * sizeof(std::int32_t));
    for (const auto value : vector_unit.sums()) {
        auto bits = static_cast<std::uint32_t>(value);
        for (std::size_t byte = 0; byte < sizeof(bits); ++byte) {
            bytes.push_back(static_cast<std::uint8_t>(bits & 0xff));
            bits >>= 8;
        }
    }
    const SramRequest request{next_id(), output_address_, SramWrite{std::move(bytes)}};
    dma.output_writes.write(request);
    const auto reply = dma.output_completed.read();
    if (!reply.matches(request)) {
        throw std::logic_error("Unexpected DMA reply to final output write");
    }
    finished_cycle = reply.end_cycle;
}
