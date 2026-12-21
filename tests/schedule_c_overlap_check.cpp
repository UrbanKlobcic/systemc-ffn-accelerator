#include "soc.hpp"
#include <iostream>

namespace {
SocConfig stream_config() {
    SocConfig config;
    config.schedule = Schedule::C;
    config.feature_tile_size = 2;
    config.row_group_size = 2;
    return config;
}

struct Interval {
    Cycle start, end;
};
} // namespace

SC_MODULE(OverlapCheck) {
    const Matrix projection{8, 4, std::vector<std::int8_t>(32, 1)};
    FfnSoc soc{"soc", stream_config(), {1, 1, 1, 1}, projection, projection,
               Matrix{4, 8, std::vector<std::int8_t>(32, 1)}};
    std::vector<Interval> projection_rx, down_compute;

    SC_CTOR(OverlapCheck) {
        SC_THREAD(observe_rx);
        SC_THREAD(observe_down);
    }

    void observe_rx() {
        std::uint64_t previous_bytes = 0;
        for (;;) {
            wait(soc.rx.delivered.data_written_event());
            const auto bytes = soc.rx.bytes_transferred();
            // The two INT16 operands travel in 4-byte packets. Down sends 8-byte packets.
            if (bytes - previous_bytes == 4) {
                const auto end = current_cycle();
                projection_rx.push_back({end - 3, end});  // Link startup 2 + one data cycle.
            }
            previous_bytes = bytes;
        }
    }

    void observe_down() {
        for (;;) {
            wait(soc.die.down_results.data_written_event());
            const auto end = current_cycle();
            down_compute.push_back({end - 10, end});  // One slice on one engine, 2 + 8 cycles.
        }
    }

    bool passed() const {
        if (!soc.drained() || soc.read_output() != std::vector<std::int32_t>(4, 128) ||
            projection_rx.size() != 8 || down_compute.size() != 8) {
            return false;
        }
        for (const auto& rx : projection_rx) {
            for (const auto& down : down_compute) {
                if (rx.start < down.end && down.start < rx.end) {
                    std::cout << "Projection RX [" << rx.start << ", " << rx.end
                              << ") overlaps Down compute [" << down.start << ", " << down.end << ")\n";
                    return true;
                }
            }
        }
        return false;
    }
};

int sc_main(int, char*[]) {
    OverlapCheck check{"check"};
    sc_core::sc_start();
    const bool ok = check.passed();
    std::cout << (ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
