#include "compute_die.hpp"
#include "dma_router.hpp"
#include "link.hpp"
#include <iostream>

SC_MODULE(DieProjectionCheck) {
    SharedSram sram{"sram", {}, SramBytes{1, 2}};
    DmaRouter dma{"dma"};
    LinkDirection tx{"tx", 32};
    LinkDirection rx{"rx", 32};
    ComputeDie die;
    const Cycle expected_up_arrival;
    bool passed = false;

    SC_HAS_PROCESS(DieProjectionCheck);
    DieProjectionCheck(sc_core::sc_module_name name, std::size_t engine_count)
        : sc_core::sc_module(name),
          die("die", Matrix{4, 2, {0, 0, 0, 1, 0, -1,  1,  0}},
                     Matrix{4, 2, {1, 1, 0, 1, 0,  2, -1, -1}}, engine_count),
          expected_up_arrival(engine_count == 1 ? 28 : 21) {
        dma.to_sram(sram.requests);
        dma.from_sram(sram.completed);
        dma.to_tx(tx.requests);
        die.from_tx(tx.delivered);
        die.to_rx(rx.requests);
        SC_THREAD(run);
    }

    void run() {
        // id, operation, starting_row, starting_col, num_rows, num_cols
        die.commands.write({20, ComputeOp::gate, 2, 0, 2, 2});
        die.commands.write({21, ComputeOp::up,   2, 0, 2, 2});
        dma.tx_reads.write({10, PacketKind::input_x, 0, 2, 0});

        while (!die.x_ready.read()) {
            wait(die.x_ready.value_changed_event());
        }
        const Cycle loaded = current_cycle();

        const auto gate = rx.delivered.read();
        const Cycle gate_arrival = current_cycle();
        const auto up = rx.delivered.read();
        const Cycle up_arrival = current_cycle();

        using I16 = std::vector<std::int16_t>;
        const bool gate_ok = gate.id == 20 && gate.kind == PacketKind::gate
                          && gate.first_feature == 2 && gate.values == TileValues{I16{-2, 1}};
        const bool up_ok = up.id == 21 && up.kind == PacketKind::up
                        && up.first_feature == 2 && up.values == TileValues{I16{4, -3}};

        passed = gate_ok && up_ok && loaded == 5 && sram.bytes_read() == 2
              && gate_arrival == 18 && up_arrival == expected_up_arrival;

        std::cout << name() << " x=" << loaded << " Gate=" << gate_arrival
                  << " Up=" << up_arrival << '\n';
    }
};

int sc_main(int, char*[]) {
    DieProjectionCheck one{"one_engine", 1}, two{"two_engines", 2};
    sc_core::sc_start(cycles_to_time(40));
    const bool passed = one.passed && two.passed;
    std::cout << (passed ? "PASS\n" : "FAIL\n");
    return passed ? 0 : 1;
}
