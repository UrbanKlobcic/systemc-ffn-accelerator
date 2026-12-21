#include "compute.hpp"
#include <iostream>

using namespace sc_core;

SC_MODULE(BackpressureCheck) {
    ComputeEngine engine{"engine"};
    bool passed = false;

    void run() {
        const ComputeCommand a{10, ComputeOp::down,   0, 0, 128, 128};
        const ComputeCommand b{11, ComputeOp::down, 128, 0, 128, 128};

        const Cycle start = current_cycle();
        engine.requests.write(a);
        engine.requests.write(b);

        // Observe A arriving. Leave it in the FIFO.
        while (engine.completed.num_available() == 0) {
            wait(engine.completed.data_written_event());
        }
        const Cycle first_ready = current_cycle() - start;
        std::cout << "cycle " << first_ready << " first result ready\n";

        // Keep the receiver stalled for another 15 cycles.
        wait_cycles(15);
        const Cycle released = current_cycle() - start;
        const int queued = engine.requests.num_available();
        const int ready = engine.completed.num_available();
        std::cout << "cycle " << released << " queued=" << queued
                  << " completed=" << ready << '\n';

        const auto first = engine.completed.read();   // Free the slot at cycle 25.
        const auto second = engine.completed.read();  // Block until B arrives.
        const Cycle second_received = current_cycle() - start;
        std::cout << first << '\n' << second << '\n';

        // Give an accidental extra completion time to show up.
        wait_cycles(11);
        const bool drained = engine.requests.num_available() == 0
                          && engine.completed.num_available() == 0;

        const bool first_ok = first.command.id == a.id
                           && first.start_cycle == start
                           && first.end_cycle == start + 10;

        const bool second_ok = second.command.id == b.id
                            && second.start_cycle == start + 25
                            && second.end_cycle == start + 35;

        passed = first_ready == 10 && released == 25
              && queued == 1 && ready == 1
              && first_ok && second_ok && second_received == 35 && drained;

        sc_stop();
    }

    SC_CTOR(BackpressureCheck) { SC_THREAD(run); }
};

int sc_main(int, char*[]) {
    BackpressureCheck test{"test"};
    sc_start(cycles_to_time(60));
    std::cout << (test.passed ? "PASS\n" : "FAIL\n");
    return test.passed ? 0 : 1;
}
