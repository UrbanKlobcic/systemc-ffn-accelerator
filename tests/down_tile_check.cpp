#include "compute_die.hpp"
#include "trace.hpp"
#include <algorithm>
#include <iostream>

SC_MODULE(DownTileCheck) {
    sc_core::sc_fifo<TilePacket> inputs{"inputs", 2}, projections{"projections", 2};
    const Matrix projection{3, 5, std::vector<std::int8_t>(15)};
    CycleTrace trace;
    ComputeDie die{"die", projection, projection,
                   Matrix{5, 3, {1, 2, -1, -2, 3, 2, 4, 0, -3, -1, -4, 4, 2, -2, -5}},
                   2, ComputeTiming{1, 8, 2}, 1, 2, &trace};
    bool passed = false;

    SC_CTOR(DownTileCheck) {
        die.from_tx(inputs);
        die.to_rx(projections);
        SC_THREAD(run);
    }

    void run() {
        using I8 = std::vector<std::int8_t>;
        using I32 = std::vector<std::int32_t>;
        inputs.write({1, PacketKind::input_x, 0, 0, I8(5)});
        die.down_commands.write({10, ComputeOp::down, 0, 0, 4, 2});
        die.down_commands.write({11, ComputeOp::down, 4, 0, 1, 2});
        wait_cycles(7);
        const bool waited_for_z = !die.stats().first_down_start;
        inputs.write({2, PacketKind::z, 0, 0, I8{2, -1}});

        // Both engines start at 7. The last row finishes after 18 cycles, the first four after 66.
        const auto tail = die.down_results.read();
        const bool tail_ok = current_cycle() == 25 && die.retired_z_tiles.read() == 0 &&
            tail.id == 11 && tail.kind == PacketKind::down_partial && tail.first_row == 4 &&
            tail.first_feature == 0 && tail.values == TileValues{I32{6}};
        const auto head = die.down_results.read();
        const bool head_ok = current_cycle() == 73 && die.retired_z_tiles.read() == 1 &&
            head.id == 10 && head.first_row == 0 && head.values == TileValues{I32{0, -7, 8, 2}};

        // The only die slot is now reusable for column 2.
        inputs.write({3, PacketKind::z, 2, 0, I8{3}});
        die.down_commands.write({12, ComputeOp::down, 0, 2, 5, 1});
        const auto last = die.down_results.read();
        const auto& intervals = trace.intervals();
        const bool held_for_both_engines = std::any_of(intervals.begin(), intervals.end(),
            [](const TraceInterval& row) {
                return row.action == "retain_z" && row.id == 2 && row.tile.first_feature == 0 &&
                       row.start_cycle == 7 && row.end_cycle == 73;
            });
        passed = waited_for_z && tail_ok && head_ok && held_for_both_engines && current_cycle() == 115 &&
            die.retired_z_tiles.read() == 2 && die.stats().peak_z_slots == 1 &&
            last.id == 12 && last.first_feature == 2 &&
            last.values == TileValues{I32{-3, 6, -9, 12, -15}};
    }
};

int sc_main(int, char*[]) {
    DownTileCheck check{"check"};
    sc_core::sc_start();
    std::cout << (check.passed ? "PASS\n" : "FAIL\n");
    return check.passed ? 0 : 1;
}
