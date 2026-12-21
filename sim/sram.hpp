#pragma once

#include "timing.hpp"
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <variant>
#include <vector>

class CycleTrace;

using SramBytes = std::vector<std::uint8_t>;

struct SramRead  { std::size_t num_bytes{}; };
struct SramWrite { SramBytes data; };

struct SramRequest {
    unsigned id{};
    std::size_t byte_address{};
    std::variant<SramRead, SramWrite> access;
};

struct SramCompletion {
    unsigned id{};
    Cycle start_cycle{}, end_cycle{};
    SramBytes read_data;

    bool matches(const SramRequest& request) const {
        const auto* read = std::get_if<SramRead>(&request.access);
        return id == request.id && read_data.size() == (read ? read->num_bytes : 0);
    }
};

inline std::ostream& operator<<(std::ostream& out, const SramRequest& r) {
    return out << "id=" << r.id << " address=" << r.byte_address;
}

inline std::ostream& operator<<(std::ostream& out, const SramCompletion& r) {
    return out << "id=" << r.id << " [" << r.start_cycle << ", " << r.end_cycle << ')';
}

struct SramConfig {
    std::size_t capacity_bytes = 64 * 1024;
    std::size_t bytes_per_cycle = 32;
    Cycle startup_cycles = 1;
};

SC_MODULE(SharedSram) {
    sc_core::sc_fifo<SramRequest> requests{"requests", 2};
    sc_core::sc_fifo<SramCompletion> completed{"completed", 1};

    SC_HAS_PROCESS(SharedSram);
    SharedSram(sc_core::sc_module_name name, SramConfig config = {},
               const SramBytes& initial_image = {}, CycleTrace* trace = nullptr);

    std::uint64_t bytes_read() const { return bytes_read_; }
    std::uint64_t bytes_written() const { return bytes_written_; }
    const SramBytes& debug_contents() const { return memory_; }

private:
    const SramConfig config_;
    CycleTrace* trace_;
    SramBytes memory_;
    std::uint64_t bytes_read_{}, bytes_written_{};
    void run();
};
