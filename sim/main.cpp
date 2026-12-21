#include "report.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
constexpr unsigned seed = 42;

struct Workload {
    std::vector<std::int8_t> x;
    Matrix gate, up, down;
};

Workload make_workload(std::string_view fixture, SocConfig& config) {
    if (fixture == "toy") {
        config.feature_tile_size = 2;
        config.row_group_size = 1;
        return {{1, 2}, {4, 2, {0, 0, 0, 1, 0, -1, 1, 0}},
                {4, 2, {1, 1, 0, 1, 0, 2, -1, -1}}, {2, 4, {1, 2, 3, 4, 4, 3, 2, 1}}};
    }
    if (fixture == "overlap") {
        config.feature_tile_size = 2;
        config.row_group_size = 2;
        const Matrix projection{8, 4, std::vector<std::int8_t>(32, 1)};
        return {{1, 1, 1, 1}, projection, projection, {4, 8, std::vector<std::int8_t>(32, 1)}};
    }

    std::size_t d = 896, f = 4864;
    if (fixture == "ragged") {
        d = 5;
        f = 7;
        config.feature_tile_size = 3;
        config.row_group_size = 2;
    } else if (fixture != "full") {
        throw std::invalid_argument("Expected --case toy, overlap, ragged or full");
    }
    std::mt19937 rng(seed);
    auto values = [&rng](std::size_t n) {
        std::vector<std::int8_t> data(n);
        for (auto& value : data) {
            value = static_cast<std::int8_t>(static_cast<int>(rng() % 16) - 8);
        }
        return data;
    };
    return {values(d), {f, d, values(f * d)}, {f, d, values(f * d)}, {d, f, values(d * f)}};
}

template <typename T>
void parse_positive(std::string_view text, T& result) {
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end || result <= 0) {
        throw std::invalid_argument("Expected a positive integer");
    }
}

std::size_t slice_count(std::size_t length, std::size_t tile, std::size_t slice) {
    std::size_t count = 0;
    while (length) {
        const auto width = std::min(tile, length);
        count += 1 + (width - 1) / slice;
        length -= width;
    }
    return count;
}

bool check(const FfnSoc& soc, Schedule policy, const SocConfig& config,
           const Workload& w, const FfnResult& reference) {
    const auto d = w.x.size(), f = w.gate.rows;
    const auto tiles = 1 + (f - 1) / config.feature_tile_size;
    const auto groups = 1 + (d - 1) / config.row_group_size;
    const auto feature_slices = slice_count(f, config.feature_tile_size, config.compute.slice_size);
    const auto projection_slices = feature_slices * slice_count(d, d, config.compute.slice_size);
    const auto down_slices = feature_slices * slice_count(d, config.row_group_size, config.compute.slice_size);
    const auto stored = policy == Schedule::A ? 5 * f : policy == Schedule::B ? f : 0;
    const auto& stats = soc.die.stats();
    const bool phase_order = policy == Schedule::C ? !soc.z_store_barrier
        : soc.z_store_barrier && stats.first_down_start &&
          *stats.first_down_start >= *soc.z_store_barrier;
    return soc.drained() && phase_order && soc.read_output() == reference.y &&
           soc.sram.bytes_read() == d + stored && soc.sram.bytes_written() == 4 * d + stored &&
           soc.tx.bytes_transferred() == d + f && soc.rx.bytes_transferred() == 4 * f + 4 * d * tiles &&
           soc.tx.packets_transferred() == 1 + tiles && soc.rx.packets_transferred() == (2 + groups) * tiles &&
           stats.gate == tiles && stats.up == tiles && stats.down == groups * tiles &&
           stats.slices == 2 * projection_slices + down_slices &&
           stats.peak_z_slots > 0 && stats.peak_z_slots <= config.z_slots;
}

constexpr const char* usage =
    "ffn_compare [--case full|toy|overlap|ragged] [--engines N] [--rx N] [--z-slots N] "
    "[--depth N] [--csv] [--trace FILE]\n"
    "  --csv prints the schedule comparison as CSV.\n"
    "  --trace FILE writes Schedule C resource intervals as CSV.";
} // namespace

int sc_main(int argc, char* argv[]) {
    try {
        SocConfig config;
        std::string_view fixture = "full";
        bool csv = false;
        std::string trace_path;
        for (int i = 1; i < argc; ++i) {
            const std::string_view option = argv[i];
            if (option == "--help") {
                std::cout << usage << '\n';
                return 0;
            }
            if (option == "--csv") {
                csv = true;
                continue;
            }
            if (++i == argc) {
                throw std::invalid_argument(usage);
            }
            const std::string_view value = argv[i];
            if (option == "--case") fixture = value;
            else if (option == "--trace" && !value.empty()) trace_path = value;
            else if (option == "--engines") parse_positive(value, config.engines);
            else if (option == "--rx") parse_positive(value, config.rx_bytes_per_cycle);
            else if (option == "--z-slots") parse_positive(value, config.z_slots);
            else if (option == "--depth") parse_positive(value, config.result_depth);
            else throw std::invalid_argument(usage);
        }

        const auto w = make_workload(fixture, config);
        const auto reference = run_reference(w.gate, w.up, w.down, w.x);
        if (fixture == "toy" && reference.y != std::vector<std::int32_t>{-3, 8}) {
            throw std::logic_error("Toy reference differs from the hand calculation");
        }

        Comparison runs{{
            {Schedule::A, "A", "Store g,u,z"},
            {Schedule::B, "B", "Store z"},
            {Schedule::C, "C", "Stream all"},
        }};
        for (auto& run : runs) {
            config.schedule = run.policy;
            const bool collect = !csv || (run.policy == Schedule::C && !trace_path.empty());
            run.model = std::make_unique<FfnSoc>(run.name, config, w.x, w.gate, w.up, w.down,
                                                 collect ? &run.trace : nullptr);
        }
        sc_core::sc_start();  // Each model records its own final SRAM commit. Idle workers yield.
        bool all_ok = true;
        if (csv) {
            std::cout << "case,schedule,engines,rx_B_per_cycle,z_slots,depth,cycles,sram_read_B,"
                         "sram_write_B,sram_total_B,tx_B,rx_B,first_down_cycle,last_projection_cycle,check\n";
        }
        for (auto& run : runs) {
            const auto& soc = *run.model;
            run.passed = check(soc, run.policy, config, w, reference);
            all_ok = all_ok && run.passed;
            if (csv) {
                const auto read = soc.sram.bytes_read(), written = soc.sram.bytes_written();
                std::cout << fixture << ',' << run.name << ',' << config.engines << ','
                          << config.rx_bytes_per_cycle << ',' << config.z_slots << ',' << config.result_depth
                          << ',' << soc.finished_cycle.value_or(0) << ',' << read << ',' << written
                          << ',' << read + written << ',' << soc.tx.bytes_transferred() << ','
                          << soc.rx.bytes_transferred() << ',' << soc.die.stats().first_down_start.value_or(0)
                          << ',' << soc.die.stats().last_projection_end << ',' << (run.passed ? "PASS" : "FAIL") << '\n';
            }
            if (!soc.finished_cycle) {
                std::cerr << run.name << " stalled after " << soc.die.received_z_tiles.read()
                          << " z arrivals and " << soc.vector_unit.completed_adds.read() << " additions\n";
            }
        }
        if (!csv) print_report(runs, config, fixture, w.x, reference, seed);
        if (!trace_path.empty()) {
            std::ofstream file(trace_path);
            if (!file) throw std::runtime_error("Cannot open trace file " + trace_path);
            runs.back().trace.write_csv(file);  // Schedule C
            file.close();
            if (!file) throw std::runtime_error("Cannot write trace file " + trace_path);
        }
        return all_ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
