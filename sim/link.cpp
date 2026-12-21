#include "link.hpp"
#include "trace.hpp"
#include <stdexcept>

LinkDirection::LinkDirection(sc_core::sc_module_name name, std::size_t bytes_per_cycle,
                             Cycle startup_cycles, CycleTrace* trace)
    : sc_core::sc_module(name), bytes_per_cycle_(bytes_per_cycle),
      startup_cycles_(startup_cycles), trace_(trace) {
    if (bytes_per_cycle_ == 0) {
        throw std::invalid_argument("Link bandwidth must be positive");
    }
    SC_THREAD(run);
}

void LinkDirection::run() {
    for (;;) {
        while (delivered.num_free() == 0) {
            wait(delivered.data_read_event());
        }

        const auto packet = requests.read();
        const auto bytes = packet.payload_bytes();

        Cycle data_cycles = bytes / bytes_per_cycle_;
        if (bytes % bytes_per_cycle_ != 0) {
            ++data_cycles;
        }

        const Cycle start = current_cycle();
        wait_cycles(startup_cycles_ + data_cycles);
        delivered.write(packet);
        if (trace_) trace_->record_transfer(basename(), packet, start, current_cycle());
        bytes_ += bytes;
        ++packets_;
    }
}
