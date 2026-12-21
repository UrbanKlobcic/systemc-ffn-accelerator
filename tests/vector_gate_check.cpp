#include "vector_unit.hpp"
#include <iostream>

SC_MODULE(VectorGateCheck) {
    VectorUnit unit{"unit"};
    bool passed = false;

    void run() {
        using Values16 = std::vector<std::int16_t>;
        using Values8 = std::vector<std::int8_t>;

        unit.gate_pairs.write({
            3,
            {1, PacketKind::gate, 0, 0, Values16(128, 2)},
            {2, PacketKind::up,   0, 0, Values16(128, 2)}
        });

        Values16 tail_g(17, -2), tail_u(17, 4);
        tail_g.back() = 1;
        tail_u.back() = -3;
        unit.gate_pairs.write({
            6,
            {4, PacketKind::gate, 128, 0, tail_g},
            {5, PacketKind::up,   128, 0, tail_u}
        });

        const auto full = unit.z_tiles.read();
        const Cycle full_end = current_cycle();
        const auto tail = unit.z_tiles.read();
        const Cycle tail_end = current_cycle();

        Values8 expected_tail(17, -1);
        expected_tail.back() = -2;

        const bool full_ok = full_end == 10 && full.id == 3
                          && full.kind == PacketKind::z && full.first_feature == 0
                          && full.values == TileValues{Values8(128, 4)};
        const bool tail_ok = tail_end == 14 && tail.id == 6
                          && tail.kind == PacketKind::z && tail.first_feature == 128
                          && tail.values == TileValues{expected_tail};
        passed = full_ok && tail_ok;

        std::cout << "cycle " << full_end << "  " << full << '\n'
                  << "cycle " << tail_end << "  " << tail << '\n';
        sc_core::sc_stop();
    }

    SC_CTOR(VectorGateCheck) { SC_THREAD(run); }
};

int sc_main(int, char*[]) {
    VectorGateCheck test{"test"};
    sc_core::sc_start(cycles_to_time(30));
    std::cout << (test.passed ? "PASS\n" : "FAIL\n");
    return test.passed ? 0 : 1;
}
