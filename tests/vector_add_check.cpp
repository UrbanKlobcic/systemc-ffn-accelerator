#include "vector_unit.hpp"
#include <iostream>

SC_MODULE(VectorAddCheck) {
    VectorUnit unit{"unit", {}, 130};
    bool passed = false;

    Cycle wait_for_adds(std::uint64_t count) {
        while (unit.completed_adds.read() < count) {
            wait(unit.completed_adds.value_changed_event());
        }
        return current_cycle();
    }

    void run() {
        using I16 = std::vector<std::int16_t>;
        using I32 = std::vector<std::int32_t>;

        unit.gate_pairs.write({3, {1, PacketKind::gate, 0, 0, I16{2}},
                                  {2, PacketKind::up,   0, 0, I16{2}}});
        unit.down_partials.write({7, PacketKind::down_partial,   0, 128, I32{8, 12}});
        unit.down_partials.write({8, PacketKind::down_partial, 128, 128, I32{-11, -4}});
        unit.gate_pairs.write({6, {4, PacketKind::gate, 128, 0, I16{1}},
                                  {5, PacketKind::up,   128, 0, I16{-3}}});

        while (unit.z_tiles.num_available() == 0) {
            wait(unit.z_tiles.data_written_event());
        }
        const Cycle first_z_ready = current_cycle();  // Leave this z in its FIFO.

        const Cycle first_add = wait_for_adds(1);
        const bool first_sum_ok = unit.sums()[128] == 8 && unit.sums()[129] == 12;
        const Cycle second_add = wait_for_adds(2);
        const bool held = unit.z_tiles.num_available() == 1
                       && unit.gate_pairs.num_available() == 1;

        unit.down_partials.write({9, PacketKind::down_partial, 0, 0, I32(128, 1)});
        const auto first_z = unit.z_tiles.read();
        const auto second_z = unit.z_tiles.read();
        const Cycle second_z_ready = current_cycle();
        const Cycle full_add = wait_for_adds(3);

        I32 expected(130, 1);
        expected[128] = -3;
        expected[129] = 8;
        passed = first_sum_ok && held && unit.sums() == expected
              && first_z.id == 3 && second_z.id == 6
              && first_z_ready == 3 && first_add == 5 && second_add == 7
              && second_z_ready == 10 && full_add == 19;

        std::cout << "z ready at " << first_z_ready << ", " << second_z_ready << '\n'
                  << "Down commits at " << first_add << ", " << second_add
                  << ", " << full_add << '\n'
                  << "y[128]=" << unit.sums()[128] << " y[129]=" << unit.sums()[129] << '\n';
        sc_core::sc_stop();
    }

    SC_CTOR(VectorAddCheck) { SC_THREAD(run); }
};

int sc_main(int, char*[]) {
    VectorAddCheck test{"test"};
    sc_core::sc_start(cycles_to_time(35));
    std::cout << (test.passed ? "PASS\n" : "FAIL\n");
    return test.passed ? 0 : 1;
}
