#include "sram.hpp"
#include "trace.hpp"
#include <algorithm>
#include <stdexcept>

SharedSram::SharedSram(sc_core::sc_module_name name, SramConfig config,
                       const SramBytes& initial_image, CycleTrace* trace)
    : sc_core::sc_module(name), config_(config), trace_(trace), memory_(config.capacity_bytes, 0) {
    if (config_.capacity_bytes == 0 || config_.bytes_per_cycle == 0) {
        throw std::invalid_argument("SRAM capacity and bandwidth must be positive");
    }
    if (initial_image.size() > memory_.size()) {
        throw std::invalid_argument("Initial SRAM image exceeds capacity");
    }

    std::copy(initial_image.begin(), initial_image.end(), memory_.begin());
    SC_THREAD(run);
}

void SharedSram::run() {
    for (;;) {
        while (completed.num_free() == 0) {
            wait(completed.data_read_event());
        }

        const auto request = requests.read();
        const auto* write = std::get_if<SramWrite>(&request.access);
        const auto num_bytes = write ? write->data.size() : std::get<SramRead>(request.access).num_bytes;

        if (num_bytes == 0) {
            throw std::invalid_argument("Empty SRAM burst");
        }
        if (request.byte_address >= memory_.size() ||
            num_bytes > memory_.size() - request.byte_address) {
            throw std::out_of_range("SRAM burst exceeds capacity");
        }

        const Cycle start = current_cycle();
        const Cycle data_cycles = 1 + (num_bytes - 1) / config_.bytes_per_cycle;
        wait_cycles(config_.startup_cycles + data_cycles);

        auto first_byte = memory_.begin() + request.byte_address;
        SramCompletion done{request.id, start, current_cycle(), {}};
        if (write) {
            std::copy(write->data.begin(), write->data.end(), first_byte);
            bytes_written_ += num_bytes;
        } else {
            done.read_data.assign(first_byte, first_byte + num_bytes);
            bytes_read_ += num_bytes;
        }
        completed.write(done);
        if (trace_) {
            trace_->record({start, done.end_cycle, basename(), write ? "write" : "read",
                            request.id, {}, num_bytes, request.byte_address});
        }
    }
}
