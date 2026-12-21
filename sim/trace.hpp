#pragma once

#include "compute.hpp"
#include "protocol.hpp"
#include <cstddef>
#include <iosfwd>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct TraceTile {
    std::optional<std::size_t> first_feature{}, feature_count{}, first_row{}, row_count{};
};

// Service occupies [start_cycle, end_cycle). Untagged fields are empty in the CSV.
struct TraceInterval {
    Cycle start_cycle, end_cycle;
    std::string resource, action;
    unsigned id;
    TraceTile tile{};
    std::optional<std::size_t> bytes{}, byte_address{};
};

class CycleTrace {
public:
    void record(TraceInterval interval);
    void record_transfer(const char* link, const TilePacket& packet, Cycle start, Cycle end);
    void record_compute(const char* engine, const ComputeCompletion& done);

    const std::vector<TraceInterval>& intervals() const { return intervals_; }
    void write_csv(std::ostream& out) const;

private:
    std::vector<TraceInterval> intervals_;
};

inline void CycleTrace::record(TraceInterval interval) {
    intervals_.push_back(std::move(interval));
}

inline void CycleTrace::record_transfer(const char* link, const TilePacket& packet, Cycle start, Cycle end) {
    const auto count = std::visit([](const auto& values) { return values.size(); }, packet.values);
    TraceInterval interval{start, end, link, {}, packet.id, {}, packet.payload_bytes()};
    switch (packet.kind) {
    case PacketKind::input_x: interval.action = "x"; break;
    case PacketKind::gate: interval.action = "gate"; break;
    case PacketKind::up: interval.action = "up"; break;
    case PacketKind::z: interval.action = "z"; break;
    case PacketKind::down_partial: interval.action = "down_partial"; break;
    }
    if (packet.kind == PacketKind::down_partial) {
        interval.tile = {packet.first_feature, {}, packet.first_row, count};
    } else if (packet.kind != PacketKind::input_x) {
        interval.tile = {packet.first_feature, count};
    }
    record(std::move(interval));
}

inline void CycleTrace::record_compute(const char* engine, const ComputeCompletion& done) {
    const auto& cmd = done.command;
    TraceInterval interval{done.start_cycle, done.end_cycle, engine, {}, cmd.id};
    if (cmd.op == ComputeOp::down) {
        interval.action = "down";
        interval.tile = {cmd.starting_col, cmd.num_cols, cmd.starting_row, cmd.num_rows};
    } else {
        interval.action = cmd.op == ComputeOp::gate ? "gate" : "up";
        interval.tile = {cmd.starting_row, cmd.num_rows};
    }
    record(std::move(interval));
}
