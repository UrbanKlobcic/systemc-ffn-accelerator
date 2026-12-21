#include "compute_die.hpp"
#include "trace.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

ComputeDie::ComputeDie(sc_core::sc_module_name name, Matrix gate, Matrix up,
                       std::size_t engine_count, ComputeTiming timing)
    : ComputeDie(name, std::move(gate), std::move(up), Matrix{}, engine_count, timing) {}

ComputeDie::ComputeDie(sc_core::sc_module_name name, Matrix gate, Matrix up, Matrix down,
                       std::size_t engine_count, ComputeTiming timing,
                       std::size_t z_slots, int result_depth, CycleTrace* trace)
    : sc_core::sc_module(name), down_results("down_results", result_depth),
      gate_(std::move(gate)), up_(std::move(up)), down_(std::move(down)), timing_(timing),
      trace_(trace), z_slots_(z_slots) {
    if (engine_count == 0 || z_slots == 0 || !valid_weight_storage(gate_) || !valid_weight_storage(up_) ||
        gate_.rows != up_.rows || gate_.cols != up_.cols) {
        throw std::invalid_argument("Expected engines, z slots and matching Gate/Up dimensions");
    }
    if ((down_.rows || down_.cols || !down_.values.empty()) &&
        (!valid_weight_storage(down_) || down_.rows != gate_.cols || down_.cols != gate_.rows)) {
        throw std::invalid_argument("Down dimensions must transpose the projection dimensions");
    }
    engines_.init(engine_count, [timing](const char* instance, std::size_t) {
        return new ComputeEngine(instance, timing);
    });
    SC_THREAD(receive_inputs);
    SC_THREAD(run_engines);
}

ComputeDie::ZSlot* ComputeDie::find_z(std::size_t first_feature) {
    for (auto& slot : z_slots_) {
        if (!slot.values.empty() && slot.first_feature == first_feature) {
            return &slot;
        }
    }
    return nullptr;
}

void ComputeDie::retain_z(TilePacket& packet) {
    auto* z = std::get_if<std::vector<std::int8_t>>(&packet.values);
    if (retained_x_.empty() || packet.first_row != 0 || !z || z->empty() ||
        packet.first_feature >= down_.cols || z->size() > down_.cols - packet.first_feature) {
        throw std::invalid_argument("Invalid z transfer to compute die");
    }
    auto free = std::find_if(z_slots_.begin(), z_slots_.end(),
                             [](const ZSlot& slot) { return slot.values.empty(); });
    if (free == z_slots_.end() || find_z(packet.first_feature)) {
        throw std::logic_error("z arrived without a free slot or duplicates a resident tile");
    }
    *free = {packet.first_feature, 0, 0, std::move(*z), packet.id, current_cycle()};
    stats_.peak_z_slots = std::max(stats_.peak_z_slots, ++resident_);
    received_z_tiles.write(++received_);
}

void ComputeDie::receive_inputs() {
    for (;;) {
        auto packet = from_tx.read();
        if (packet.kind == PacketKind::z) {
            retain_z(packet);
            continue;
        }
        auto* x = std::get_if<std::vector<std::int8_t>>(&packet.values);
        if (packet.kind != PacketKind::input_x || packet.first_feature != 0 ||
            packet.first_row != 0 || !x || x->size() != gate_.cols) {
            throw std::invalid_argument("Expected one full INT8 input vector");
        }
        if (!retained_x_.empty()) {
            throw std::logic_error("Input x already loaded for this token");
        }
        retained_x_ = std::move(*x);
        x_ready.write(true);
    }
}

void ComputeDie::check_projection(const ComputeCommand& cmd) const {
    if ((cmd.op != ComputeOp::gate && cmd.op != ComputeOp::up) ||
        cmd.starting_col != 0 || cmd.num_cols != retained_x_.size()) {
        throw std::invalid_argument("Projection must cover all input columns");
    }
    if (cmd.num_rows == 0 || cmd.starting_row >= gate_.rows ||
        cmd.num_rows > gate_.rows - cmd.starting_row) {
        throw std::out_of_range("Invalid projection rows");
    }
}

void ComputeDie::issue_down(const ComputeCommand& cmd, ZSlot& slot) {
    if (cmd.op != ComputeOp::down || cmd.num_cols != slot.values.size() ||
        cmd.starting_row != slot.issued_rows || cmd.num_rows == 0 ||
        cmd.num_rows > down_.rows - slot.issued_rows) {
        throw std::logic_error("Down must consume each row group of the resident tile once");
    }
    slot.issued_rows += cmd.num_rows;
    if (!stats_.first_down_start) {
        stats_.first_down_start = current_cycle();
    }
}

void ComputeDie::finish(const ComputeCompletion& done) {
    const auto& cmd = done.command;
    stats_.slices += timing_.slices(cmd);
    if (cmd.op == ComputeOp::down) {
        auto* slot = find_z(cmd.starting_col);
        if (!slot) {
            throw std::logic_error("Down lost its input before completion");
        }
        auto partial = compute_down_partial_sums(down_, slot->values, cmd.starting_col,
                                                 cmd.starting_row, cmd.num_rows);
        down_results.write({cmd.id, PacketKind::down_partial, cmd.starting_col,
                            cmd.starting_row, std::move(partial)});
        ++stats_.down;
        slot->completed_rows += cmd.num_rows;
        if (slot->completed_rows == down_.rows) {
            if (trace_) {
                const auto slot_index = slot - z_slots_.data();
                trace_->record({slot->arrival_cycle, current_cycle(), "z_slot_" + std::to_string(slot_index),
                                "retain_z", slot->packet_id, {slot->first_feature, slot->values.size()}});
            }
            slot->values.clear();
            --resident_;
            retired_z_tiles.write(++retired_);
        }
    } else {
        const bool gate = cmd.op == ComputeOp::gate;
        const auto kind = gate ? PacketKind::gate : PacketKind::up;
        auto values = matvec_tiled(gate ? gate_ : up_, retained_x_, cmd.starting_row, cmd.num_rows);
        to_rx.write({cmd.id, kind, cmd.starting_row, 0, std::move(values)});
        if (gate) {
            ++stats_.gate;
        } else {
            ++stats_.up;
        }
        stats_.last_projection_end = done.end_cycle;
    }
}

void ComputeDie::run_engines() {
    while (!x_ready.read()) {
        wait(x_ready.value_changed_event());
    }
    sc_core::sc_event_or_list activity;
    activity |= commands.data_written_event();
    activity |= down_commands.data_written_event();
    activity |= received_z_tiles.value_changed_event();
    activity |= to_rx.data_read_event();
    activity |= down_results.data_read_event();
    for (auto& engine : engines_) {
        activity |= engine.completed.data_written_event();
    }

    std::vector<bool> busy(engines_.size(), false);
    int projection_in_flight = 0, down_in_flight = 0;
    bool prefer_down = false;
    std::optional<ComputeCommand> next_down;

    for (;;) {
        for (std::size_t i = 0; i < engines_.size(); ++i) {
            ComputeCompletion done;
            if (engines_[i].completed.nb_read(done)) {
                if (trace_) trace_->record_compute(engines_[i].basename(), done);
                finish(done);
                busy[i] = false;
                if (done.command.op == ComputeOp::down) {
                    --down_in_flight;
                } else {
                    --projection_in_flight;
                }
            }
        }
        for (std::size_t i = 0; i < engines_.size(); ++i) {
            if (busy[i]) {
                continue;
            }
            if (!next_down && down_commands.num_available()) {
                next_down = down_commands.read();
            }
            // Each running command owns one slot in its own result FIFO.
            auto* slot = next_down ? find_z(next_down->starting_col) : nullptr;
            const bool down_ready = slot && down_in_flight < down_results.num_free();
            const bool projection_ready = commands.num_available() > 0 &&
                                          projection_in_flight < to_rx.num_free();
            ComputeCommand cmd;
            if (down_ready && (prefer_down || !projection_ready)) {
                cmd = *next_down;
                issue_down(cmd, *slot);
                next_down.reset();
                ++down_in_flight;
                prefer_down = false;
            } else if (projection_ready) {
                cmd = commands.read();
                check_projection(cmd);
                ++projection_in_flight;
                prefer_down = true;
            } else {
                break;
            }
            engines_[i].requests.write(cmd);
            busy[i] = true;
        }
        wait(activity);
    }
}
