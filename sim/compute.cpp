#include "compute.hpp"
#include <stdexcept>

ComputeEngine::ComputeEngine(sc_core::sc_module_name name, ComputeTiming timing)
    : sc_core::sc_module(name), timing_(timing) {
    if (timing_.slice_size == 0) {
        throw std::invalid_argument("Compute slice size must be positive");
    }
    SC_THREAD(run);
}

std::size_t ComputeTiming::slices(const ComputeCommand& command) const {
    if (slice_size == 0 || command.num_rows == 0 || command.num_cols == 0) {
        throw std::invalid_argument("Compute command must cover a nonempty block");
    }
    return (1 + (command.num_rows - 1) / slice_size)
         * (1 + (command.num_cols - 1) / slice_size);
}

Cycle ComputeEngine::service_cycles(const ComputeCommand& command) const {
    return timing_.startup_cycles + timing_.cycles_per_slice * timing_.slices(command);
}

void ComputeEngine::run() {
    for (;;) {
        while (completed.num_free() == 0) {
            wait(completed.data_read_event());
        }

        const auto command = requests.read();
        const Cycle start = current_cycle();

        wait_cycles(service_cycles(command));

        completed.write({command, start, current_cycle()});
    }
}
