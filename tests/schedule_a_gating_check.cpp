#include "compute_die.hpp"
#include "link.hpp"
#include "sequencer.hpp"
#include <algorithm>
#include <iostream>
#include <utility>

struct Fixture {
    std::vector<std::int8_t> x;
    Matrix gate, up, down;
};

SC_MODULE(GatingCheck) {
    static constexpr SramConfig memory{32, 32, 1};
    const ProjectionLayout layout;
    const std::size_t tile_size;
    const Cycle projection_end;
    const std::vector<Cycle> expected_commits;
    const std::vector<std::int8_t> expected_z;

    SharedSram sram;
    DmaRouter dma;
    LinkDirection tx{"tx", 32}, rx{"rx", 32};
    ComputeDie die;
    VectorUnit vector_unit{"vector_unit"};
    ScheduleAGating gating;
    bool passed = false;

    static SramBytes initial_image(const Fixture& fixture) {
        SramBytes bytes(memory.capacity_bytes, 0xa5);
        std::copy(fixture.x.begin(), fixture.x.end(), bytes.begin());
        return bytes;
    }

    SC_HAS_PROCESS(GatingCheck);
    GatingCheck(sc_core::sc_module_name name, const Fixture& fixture, std::size_t width,
                std::size_t engines, Cycle last_projection, std::vector<Cycle> z_commits)
        : sc_core::sc_module(name), layout{fixture.x.size(), fixture.gate.rows, memory.capacity_bytes},
          tile_size(width), projection_end(last_projection), expected_commits(std::move(z_commits)),
          expected_z(run_reference(fixture.gate, fixture.up, fixture.down, fixture.x).z),
          sram("sram", memory, initial_image(fixture)), dma("dma", layout),
          die("die", fixture.gate, fixture.up, engines), gating("gating", layout, width, 1000) {

        dma.to_sram(sram.requests);
        dma.from_sram(sram.completed);
        dma.to_tx(tx.requests);
        die.from_tx(tx.delivered);
        die.to_rx(rx.requests);
        dma.from_rx(rx.delivered);

        gating.projection_bytes(dma.stored_projection_bytes);
        gating.to_dma(dma.local_requests);
        gating.from_dma(dma.local_completed);
        gating.to_vector(vector_unit.gate_pairs);
        gating.from_vector(vector_unit.z_tiles);
        SC_THREAD(run);
    }

    void run() {
        const auto input_size = layout.gate_base;  // This fixture puts x at address zero.
        dma.tx_reads.write({1, PacketKind::input_x, 0, input_size, 0});
        unsigned command_id = 10;
        std::size_t projections = 0;
        constexpr std::size_t projection_width = 2;
        for (auto op : {ComputeOp::gate, ComputeOp::up}) {
            for (std::size_t first = 0; first < layout.num_features;) {
                const auto count = std::min(projection_width, layout.num_features - first);
                die.commands.write({command_id++, op, first, 0, count, input_size});
                first += count;
                ++projections;
            }
        }

        while (dma.stored_tiles.read() < projections) {
            wait(dma.stored_tiles.value_changed_event());
        }
        const auto projection_bytes = 2 * sizeof(std::int16_t) * layout.num_features;
        const bool barrier_ok = current_cycle() == projection_end && sram.bytes_read() == input_size
                             && sram.bytes_written() == projection_bytes;
        SramBytes expected_image = sram.debug_contents();
        const auto z_base = input_size + projection_bytes;
        std::copy(expected_z.begin(), expected_z.end(), expected_image.begin() + z_base);

        std::vector<Cycle> commits;
        const auto z_tiles = 1 + (layout.num_features - 1) / tile_size;
        for (std::size_t i = 0; i < z_tiles; ++i) {
            while (gating.stored_z_tiles.read() < i + 1) {
                wait(gating.stored_z_tiles.value_changed_event());
            }
            commits.push_back(current_cycle());
        }

        passed = barrier_ok && commits == expected_commits && sram.debug_contents() == expected_image
              && sram.bytes_read() == input_size + projection_bytes
              && sram.bytes_written() == projection_bytes + expected_z.size();
        std::cout << name() << " z =";
        for (std::size_t i = 0; i < expected_z.size(); ++i) {
            const int byte = sram.debug_contents()[z_base + i];
            std::cout << ' ' << (byte < 128 ? byte : byte - 256);
        }
        std::cout << " | SRAM commits";
        for (Cycle cycle : commits) {
            std::cout << ' ' << cycle;
        }
        std::cout << " | read=" << sram.bytes_read() << " written=" << sram.bytes_written() << '\n';
    }
};

int sc_main(int, char*[]) {
    const Fixture toy{{1, 2},
        {4, 2, {0, 0, 0, 1, 0, -1, 1, 0}}, {4, 2, {1, 1, 0, 1, 0, 2, -1, -1}},
        {2, 4, {1, 2, 3, 4, 4, 3, 2, 1}}};
    // Write projections in groups of two, then read groups of three with operands up to +/-300.
    const Fixture ragged{{100, 1},
        {5, 2, {3, 0, 0, 1, 0, -2, 0, 0, 0, 1}}, {5, 2, {0, 1, -3, 0, 3, 0, 0, -3, 3, 0}},
        {2, 5, {1, 2, 3, 4, 5, 5, 4, 3, 2, 1}}};
    GatingCheck one{"one_engine", toy, 2, 1, 50, {60, 63}};
    GatingCheck two{"two_engines", toy, 2, 2, 33, {43, 46}};
    GatingCheck tail{"ragged", ragged, 3, 1, 70, {80, 83}};
    sc_core::sc_start(cycles_to_time(90));
    const bool ok = one.passed && two.passed && tail.passed;
    std::cout << (ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
