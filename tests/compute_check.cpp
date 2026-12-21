#include "compute.hpp"
#include <array>
#include <iostream>
#include <stdexcept>

using namespace sc_core;

SC_MODULE(ComputeCheck) {
    sc_vector<ComputeEngine> engines{"engine"};
    bool passed = false;

    SC_HAS_PROCESS(ComputeCheck);
    ComputeCheck(sc_module_name name, std::size_t engine_count = 1) : sc_module(name) {
        if (engine_count == 0) {
            throw std::invalid_argument("Need at least one engine");
        }
        engines.init(engine_count);
        SC_THREAD(run);
    }

    void run() {
        // id, operation, starting_row, starting_col, num_rows, num_cols
        const std::array<ComputeCommand, 4> commands{{
            {0, ComputeOp::gate,   0, 0, 128, 896},
            {1, ComputeOp::up,     0, 0, 128, 896},
            {2, ComputeOp::gate, 128, 0, 128, 896},
            {3, ComputeOp::up,   128, 0, 128, 896}
        }};

        const Cycle submitted = current_cycle();
        for (std::size_t i = 0; i < commands.size(); ++i) {
            engines[i % engines.size()].requests.write(commands[i]);
        }

        bool ok = true;
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const auto done = engines[i % engines.size()].completed.read();
            const Cycle expected_start = submitted + (i / engines.size()) * 58;

            if (done.command.id != commands[i].id || done.command.op != commands[i].op
                || done.start_cycle != expected_start
                || done.end_cycle != expected_start + 58) {
                std::cerr << name() << " unexpected interval: " << done << '\n';
                ok = false;
            }
        }

        // Check a single Down block after all four projections finish.
        const Cycle down_start = current_cycle();
        engines[0].requests.write({4, ComputeOp::down, 0, 0, 128, 128});
        const auto down = engines[0].completed.read();

        passed = ok && down.command.id == 4 && down.command.op == ComputeOp::down
                 && down.start_cycle == down_start
                 && down.end_cycle == down_start + 10;

        std::cout << "engines=" << engines.size()
                  << " projections=" << down_start - submitted
                  << " cycles, Down=" << down.end_cycle - down.start_cycle
                  << (passed ? " cycles OK\n" : " cycles FAIL\n");
    }
};

int sc_main(int, char*[]) {
    ComputeCheck one{"one", 1}, two{"two", 2}, four{"four", 4};
    sc_start(cycles_to_time(250));

    const bool ok = one.passed && two.passed && four.passed;
    std::cout << (ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
