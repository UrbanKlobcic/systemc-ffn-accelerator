#pragma once

#include "timing.hpp"
#include <cstddef>
#include <ostream>

enum class ComputeOp { gate, up, down };

struct ComputeCommand {
    unsigned id{};
    ComputeOp op{};
    std::size_t starting_row{}, starting_col{};
    std::size_t num_rows{}, num_cols{};
};

struct ComputeCompletion {
    ComputeCommand command;
    Cycle start_cycle{}, end_cycle{};
};

inline std::ostream& operator<<(std::ostream& out, const ComputeCommand& c) {
    return out << "cmd=" << c.id << " shape=" << c.num_rows << 'x' << c.num_cols;
}

inline std::ostream& operator<<(std::ostream& out, const ComputeCompletion& c) {
    return out << c.command << " [" << c.start_cycle << ", " << c.end_cycle << ')';
}

struct ComputeTiming {
    std::size_t slice_size = 128;  // Rows and columns per logical square slice.
    Cycle cycles_per_slice = 8;
    Cycle startup_cycles = 2;

    std::size_t slices(const ComputeCommand& command) const;
};

SC_MODULE(ComputeEngine) {
    sc_core::sc_fifo<ComputeCommand> requests{"requests", 4};
    sc_core::sc_fifo<ComputeCompletion> completed{"completed", 1};

    SC_HAS_PROCESS(ComputeEngine);
    ComputeEngine(sc_core::sc_module_name name, ComputeTiming timing = {});

private:
    const ComputeTiming timing_;
    Cycle service_cycles(const ComputeCommand& command) const;
    void run();
};
