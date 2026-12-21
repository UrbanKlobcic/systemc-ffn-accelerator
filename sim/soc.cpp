#include "soc.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {
ProjectionLayout make_layout(std::size_t model_width, const Matrix& gate, const Matrix& down,
                             std::size_t capacity) {
    if (gate.cols != model_width || down.rows != model_width || down.cols != gate.rows) {
        throw std::invalid_argument("FFN input, projection and Down dimensions must match");
    }
    return {model_width, gate.rows, capacity};
}

std::size_t group_count(std::size_t length, std::size_t width) {
    if (length == 0 || width == 0) {
        throw std::invalid_argument("FFN dimensions and tile sizes must be positive");
    }
    return 1 + (length - 1) / width;
}

std::size_t output_address(const ProjectionLayout& layout, std::size_t rows) {
    // All policies use the same byte map: x, INT16 g, INT16 u, INT8 z, INT32 y.
    layout.validate_capacity(true);
    const auto address = layout.gate_base + 5 * layout.num_features;
    if (rows > (layout.sram_capacity - address) / sizeof(std::int32_t)) {
        throw std::out_of_range("Final output exceeds SRAM capacity");
    }
    return address;
}
} // namespace

FfnSoc::FfnSoc(sc_core::sc_module_name name, SocConfig config, const std::vector<std::int8_t>& x,
               Matrix gate, Matrix up, Matrix down, CycleTrace* trace)
    : sc_core::sc_module(name), config_(config), model_width_(x.size()),
      layout_(make_layout(model_width_, gate, down, config.sram.capacity_bytes)),
      num_tiles_(group_count(gate.rows, config.feature_tile_size)),
      num_groups_(group_count(model_width_, config.row_group_size)),
      output_address_(output_address(layout_, model_width_)), next_id_(0),
      sram("sram", config.sram, SramBytes(x.begin(), x.end()), trace), dma("dma", layout_),
      tx("tx", config.tx_bytes_per_cycle, LinkDirection::default_startup_cycles, trace),
      rx("rx", config.rx_bytes_per_cycle, LinkDirection::default_startup_cycles, trace),
      die("die", std::move(gate), std::move(up), std::move(down), config.engines,
          config.compute, config.z_slots, config.result_depth, trace),
      vector_unit("vector", config.vector, model_width_, config.result_depth, trace),
      projection_results_("projection_results", config.result_depth),
      projection_stores_("projection_stores", config.result_depth) {
    dma.to_sram(sram.requests);
    dma.from_sram(sram.completed);
    dma.to_tx(dma_activations_);
    dma.from_rx(projection_stores_);
    die.from_tx(tx.delivered);
    die.to_rx(projection_results_);

    if (config.schedule == Schedule::A) {
        gating_a_ = std::make_unique<ScheduleAGating>("gating_a", layout_,
                                                      config.feature_tile_size, 0);
        next_id_ = 3ULL * num_tiles_;  // The A gating sequencer owns the first three IDs per tile.
        gating_a_->projection_bytes(dma.stored_projection_bytes);
        gating_a_->to_dma(dma.local_requests);
        gating_a_->from_dma(dma.local_completed);
        gating_a_->to_vector(vector_unit.gate_pairs);
        gating_a_->from_vector(vector_unit.z_tiles);
    }
    if (config.schedule == Schedule::B) {
        SC_THREAD(store_b_tiles);
    }
    SC_THREAD(issue_projections);
    SC_THREAD(issue_down_commands);
    SC_THREAD(transmit_activations);
    SC_THREAD(arbitrate_rx);
    SC_THREAD(route_rx);
    SC_THREAD(write_output);
}

unsigned FfnSoc::next_id() {
    if (next_id_ > std::numeric_limits<unsigned>::max()) {
        throw std::overflow_error("FFN run exhausted packet IDs");
    }
    return static_cast<unsigned>(next_id_++);
}

std::size_t FfnSoc::tile_width(std::size_t first_feature) const {
    return std::min(config_.feature_tile_size, layout_.num_features - first_feature);
}

void FfnSoc::arbitrate_rx() {
    // Book a receive slot when a packet enters the shared link. Release the
    // reservation when route_rx places it into the physical destination FIFO.
    std::size_t launched_projection = 0, launched_down = 0;
    bool prefer_down = false;
    sc_core::sc_event_or_list activity;
    activity |= projection_results_.data_written_event();
    activity |= die.down_results.data_written_event();
    activity |= rx.requests.data_read_event();
    activity |= projection_stores_.data_read_event();
    activity |= vector_unit.down_partials.data_read_event();
    activity |= routed_projections_.value_changed_event();
    activity |= routed_down_.value_changed_event();

    for (;;) {
        const auto projection_in_transit = launched_projection - routed_projections_.read();
        const auto down_in_transit = launched_down - routed_down_.read();
        // Streaming policies already reserved both operands when admitting a pair.
        const bool projection_room = config_.schedule != Schedule::A ||
            projection_in_transit < static_cast<std::size_t>(projection_stores_.num_free());
        const bool down_room =
            down_in_transit < static_cast<std::size_t>(vector_unit.down_partials.num_free());
        const bool projection_ready = projection_results_.num_available() && projection_room;
        const bool down_ready = die.down_results.num_available() && down_room;

        if (rx.requests.num_free() == 0 || (!projection_ready && !down_ready)) {
            wait(activity);
        } else if (down_ready && (prefer_down || !projection_ready)) {
            rx.requests.write(die.down_results.read());
            ++launched_down;
            prefer_down = false;
        } else {
            rx.requests.write(projection_results_.read());
            ++launched_projection;
            prefer_down = true;
        }
    }
}

void FfnSoc::route_rx() {
    std::optional<TilePacket> gate, up;
    std::size_t next_feature = 0;
    for (;;) {
        auto packet = rx.delivered.read();
        if (packet.kind == PacketKind::down_partial) {
            vector_unit.down_partials.write(packet);
            routed_down_.write(routed_down_.read() + 1);
            continue;
        }
        if (packet.kind != PacketKind::gate && packet.kind != PacketKind::up) {
            throw std::logic_error("Unexpected packet on RX");
        }
        if (config_.schedule == Schedule::A) {
            projection_stores_.write(packet);
        } else {
            auto& operand = packet.kind == PacketKind::gate ? gate : up;
            if (operand || packet.first_feature != next_feature) {
                throw std::logic_error("Projection did not match the admitted Gate/Up pair");
            }
            operand = std::move(packet);
            if (gate && up) {
                vector_unit.gate_pairs.write({next_id(), std::move(*gate), std::move(*up)});
                gate.reset();
                up.reset();
                next_feature += tile_width(next_feature);
            }
        }
        routed_projections_.write(routed_projections_.read() + 1);
    }
}

std::vector<std::int32_t> FfnSoc::read_output() const {
    if (!finished_cycle) {
        throw std::logic_error("Final y has not committed to SRAM");
    }
    const auto& memory = sram.debug_contents();
    std::vector<std::int32_t> output(model_width_);
    for (std::size_t row = 0; row < output.size(); ++row) {
        std::uint32_t bits = 0;
        for (std::size_t byte = 0; byte < sizeof(bits); ++byte) {
            const auto part = memory[output_address_ + row * sizeof(bits) + byte];
            bits |= static_cast<std::uint32_t>(part) << (8 * byte);
        }
        const auto signed_value = bits <= std::numeric_limits<std::int32_t>::max()
                                ? static_cast<std::int64_t>(bits)
                                : static_cast<std::int64_t>(bits) - (std::int64_t{1} << 32);
        output[row] = static_cast<std::int32_t>(signed_value);
    }
    return output;
}

bool FfnSoc::drained() const {
    return finished_cycle && die.retired_z_tiles.read() == num_tiles_ &&
        vector_unit.completed_adds.read() == num_tiles_ * num_groups_ &&
        !dma_activations_.num_available() && !projection_results_.num_available() &&
        !projection_stores_.num_available() && !die.commands.num_available() &&
        !die.down_commands.num_available() && !die.down_results.num_available() &&
        !tx.requests.num_available() && !tx.delivered.num_available() &&
        !rx.requests.num_available() && !rx.delivered.num_available() &&
        !vector_unit.gate_pairs.num_available() && !vector_unit.z_tiles.num_available() &&
        !vector_unit.down_partials.num_available() && !dma.tx_reads.num_available() &&
        !dma.local_requests.num_available() && !dma.local_completed.num_available() &&
        !dma.output_writes.num_available() && !dma.output_completed.num_available() &&
        !sram.requests.num_available() && !sram.completed.num_available();
}
