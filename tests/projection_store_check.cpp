#include "compute_die.hpp"
#include "dma_router.hpp"
#include "link.hpp"
#include <array>
#include <iostream>

SC_MODULE(ProjectionStoreCheck) {
    using Times = std::array<Cycle, 4>;
    static constexpr SramConfig memory{19, 32, 1};

    static SramBytes initial_image() {
        SramBytes bytes(memory.capacity_bytes, 0xa5);
        bytes[0] = 1;
        bytes[1] = 2;
        return bytes;
    }

    SharedSram sram{"sram", memory, initial_image()};
    DmaRouter dma{"dma", {2, 4, memory.capacity_bytes}};
    LinkDirection tx{"tx", 32}, rx{"rx", 32};
    ComputeDie die;
    Times expected_times;
    bool passed = false;

    SC_HAS_PROCESS(ProjectionStoreCheck);
    ProjectionStoreCheck(sc_core::sc_module_name name, std::size_t engines, Times times)
        : sc_core::sc_module(name),
          die("die", Matrix{4, 2, {0, 0, 0, 1, 0, -1,  1,  0}},
                     Matrix{4, 2, {1, 1, 0, 1, 0,  2, -1, -1}}, engines),
          expected_times(times) {
        dma.to_sram(sram.requests);
        dma.from_sram(sram.completed);
        dma.to_tx(tx.requests);
        die.from_tx(tx.delivered);
        die.to_rx(rx.requests);
        dma.from_rx(rx.delivered);
        SC_THREAD(run);
    }

    void run() {
        die.commands.write({20, ComputeOp::gate, 0, 0, 2, 2});
        die.commands.write({21, ComputeOp::gate, 2, 0, 2, 2});
        die.commands.write({22, ComputeOp::up,   0, 0, 2, 2});
        die.commands.write({23, ComputeOp::up,   2, 0, 2, 2});
        dma.tx_reads.write({10, PacketKind::input_x, 0, 2, 0});

        Times commits{};
        for (std::size_t i = 0; i < commits.size(); ++i) {
            while (dma.stored_tiles.read() < i + 1) {
                wait(dma.stored_tiles.value_changed_event());
            }
            commits[i] = current_cycle();
        }

        const SramBytes expected{
            1, 2,                                // x
            0, 0,  2, 0,  0xfe, 0xff,  1, 0,    // g = [0, 2, -2, 1]
            3, 0,  2, 0,  4, 0,        0xfd, 0xff, // u = [3, 2, 4, -3]
            0xa5
        };
        passed = commits == expected_times && sram.debug_contents() == expected
              && sram.bytes_read() == 2 && sram.bytes_written() == 16;

        std::cout << name() << " SRAM commits";
        for (Cycle cycle : commits) {
            std::cout << ' ' << cycle;
        }
        std::cout << '\n';
    }
};

int sc_main(int, char*[]) {
    ProjectionStoreCheck one{"one_engine", 1, {20, 30, 40, 50}};
    ProjectionStoreCheck two{"two_engines", 2, {20, 23, 30, 33}};
    sc_core::sc_start(cycles_to_time(70));
    const bool ok = one.passed && two.passed;
    std::cout << (ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
