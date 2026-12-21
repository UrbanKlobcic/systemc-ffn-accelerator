#include "vector_unit.hpp"
#include "ffn.hpp"
#include "trace.hpp"
#include <stdexcept>

VectorUnit::VectorUnit(sc_core::sc_module_name name, VectorTiming timing,
                       std::size_t num_output_rows, int down_depth, CycleTrace* trace)
    : sc_core::sc_module(name), down_partials("down_partials", down_depth),
      timing_(timing), trace_(trace), sums_(num_output_rows, 0) {

    if (timing_.lanes == 0) {
        throw std::invalid_argument("Vector unit needs at least one lane");
    }
    SC_THREAD(run);
}

Cycle VectorUnit::lane_cycles(std::size_t count) const {
    return 1 + (count - 1) / timing_.lanes;  // Both callers check for a nonempty tile.
}

void VectorUnit::gate(const GatePair& pair) {
    if (pair.gate.kind != PacketKind::gate || pair.up.kind != PacketKind::up ||
        pair.gate.first_feature != pair.up.first_feature) {
        throw std::invalid_argument("Expected Gate and Up for the same feature range");
    }

    using Values16 = std::vector<std::int16_t>;
    const auto* g = std::get_if<Values16>(&pair.gate.values);
    const auto* u = std::get_if<Values16>(&pair.up.values);
    if (!g || !u || g->empty() || g->size() != u->size()) {
        throw std::invalid_argument("Expected equally sized, nonempty INT16 tiles");
    }

    const Cycle start = current_cycle();
    wait_cycles(timing_.gate_startup_cycles + lane_cycles(g->size()));
    z_tiles.write({pair.z_id, PacketKind::z, pair.gate.first_feature, 0,
                   silu_mul_tile(*g, *u)});
    if (trace_) {
        trace_->record({start, current_cycle(), basename(), "make_z", pair.z_id,
                        {pair.gate.first_feature, g->size()}});
    }
    completed_gates.write(completed_gates.read() + 1);
}

void VectorUnit::add_down(const TilePacket& packet) {
    const auto* partial = std::get_if<std::vector<std::int32_t>>(&packet.values);
    if (packet.kind != PacketKind::down_partial || !partial || partial->empty()) {
        throw std::invalid_argument("Expected a nonempty INT32 Down partial");
    }

    const Cycle start = current_cycle();
    wait_cycles(timing_.add_startup_cycles + lane_cycles(partial->size()));
    accumulate_down_partial(sums_, packet.first_row, *partial);
    if (trace_) {
        trace_->record({start, current_cycle(), basename(), "accumulate", packet.id,
                        {packet.first_feature, {}, packet.first_row, partial->size()}});
    }
    completed_adds.write(completed_adds.read() + 1);
}

void VectorUnit::run() {
    bool prefer_down = false;

    for (;;) {
        const bool gate_ready = gate_pairs.num_available() > 0 && z_tiles.num_free() > 0;
        const bool down_ready = down_partials.num_available() > 0;

        if (down_ready && (prefer_down || !gate_ready)) {
            add_down(down_partials.read());
            prefer_down = false;
        } else if (gate_ready) {
            gate(gate_pairs.read());
            prefer_down = true;
        } else {
            wait(gate_pairs.data_written_event() | down_partials.data_written_event()
                 | z_tiles.data_read_event());
        }
    }
}
