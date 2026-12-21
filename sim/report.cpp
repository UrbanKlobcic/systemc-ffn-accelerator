#include "report.hpp"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>

namespace {
struct Activity {
    Cycle engine{}, vector{}, sram{}, tx{}, rx{}, overlap{};
};

Activity measure_activity(const CycleTrace& trace) {
    // At each boundary, count the engines and RX transfers active until the next one.
    struct Change {
        int engines{}, rx{};
    };
    std::map<Cycle, Change> changes;
    Activity busy;
    for (const auto& event : trace.intervals()) {
        const auto duration = event.end_cycle - event.start_cycle;
        if (event.resource.rfind("engine_", 0) == 0) {
            busy.engine += duration;
            ++changes[event.start_cycle].engines;
            --changes[event.end_cycle].engines;
        } else if (event.resource == "rx") {
            busy.rx += duration;
            ++changes[event.start_cycle].rx;
            --changes[event.end_cycle].rx;
        } else if (event.resource == "tx") {
            busy.tx += duration;
        } else if (event.resource == "vector") {
            busy.vector += duration;
        } else if (event.resource == "sram") {
            busy.sram += duration;
        }
    }

    Change active;
    Cycle previous = 0;
    for (const auto& [cycle, change] : changes) {
        // Count a cycle only once even if two engines are busy during the same RX transfer.
        if (active.engines > 0 && active.rx > 0) {
            busy.overlap += cycle - previous;
        }
        active.engines += change.engines;
        active.rx += change.rx;
        previous = cycle;
    }
    return busy;
}

std::string count(std::uint64_t value) {
    auto digits = std::to_string(value);
    for (auto pos = digits.size(); pos > 3; pos -= 3) {
        digits.insert(pos - 3, 1, ',');
    }
    return digits;
}

std::string decimal(double value, int precision) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(precision) << value;
    return out.str();
}

std::string percent(double part, double total) {
    if (total == 0) return "-";
    return decimal(100.0 * part / total, 1) + "%";
}

std::string difference(std::uint64_t value, std::uint64_t baseline) {
    if (baseline == 0) return "-";
    if (value == baseline) return "0 (0.0%)";
    const auto delta = value > baseline ? value - baseline : baseline - value;
    const std::string sign = value > baseline ? "+" : "-";
    return sign + count(delta) + " (" + sign + percent(delta, baseline) + ")";
}

using Row = std::vector<std::string>;

void print_table(std::string_view title, const std::vector<Row>& rows) {
    // Size each column for the longest value, including the header.
    std::vector<int> widths(rows.front().size());
    int width = 0;
    for (std::size_t col = 0; col < widths.size(); ++col) {
        for (const auto& row : rows) {
            widths[col] = std::max(widths[col], static_cast<int>(row[col].size()));
        }
        width += widths[col] + (col == 0 ? 0 : 2);
    }
    std::cout << '\n' << title << '\n';
    for (std::size_t i = 0; i < rows.size(); ++i) {
        std::cout << std::left << std::setw(widths[0]) << rows[i][0] << std::right;
        for (std::size_t col = 1; col < widths.size(); ++col) {
            std::cout << "  " << std::setw(widths[col]) << rows[i][col];
        }
        std::cout << '\n';
        if (i == 0) std::cout << std::string(width, '-') << '\n';
    }
}

template <typename T>
void print_vector(const std::vector<T>& values) {
    std::cout << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) std::cout << ", ";
        std::cout << +values[i];
    }
    std::cout << ']';
}
} // namespace

void print_report(const Comparison& runs, const SocConfig& config, std::string_view fixture,
                  const std::vector<std::int8_t>& x, const FfnResult& reference, unsigned seed) {
    const auto d = x.size(), f = reference.z.size();
    const auto tiles = 1 + (f - 1) / config.feature_tile_size;
    const auto groups = 1 + (d - 1) / config.row_group_size;
    const auto& timing = config.compute;
    const auto& baseline = *runs.front().model;
    std::cout << "SystemC FFN | " << fixture << " | 1 token | " << count(d) << " -> "
              << count(f) << " -> " << count(d) << " | " << count(3 * d * f) << " MACs";
    if (fixture == "full" || fixture == "ragged") std::cout << " | seed " << seed;
    std::cout << "\nTiling      " << tiles << " feature tiles (max " << config.feature_tile_size
              << ")  |  " << groups << " row groups (max " << config.row_group_size << ")\n"
              << "Commands    " << tiles << " Gate + " << tiles << " Up + " << tiles * groups
              << " Down = " << tiles * (2 + groups);
    if (runs.front().passed) {
        std::cout << "  |  " << count(baseline.die.stats().slices) << " slices of "
                  << timing.slice_size << 'x' << timing.slice_size;
    }
    std::cout << "\nHardware    Engines " << config.engines << "  |  Vector lanes " << config.vector.lanes
              << "  |  z slots " << config.z_slots << "  |  Result FIFO depth " << config.result_depth
              << "\nBandwidth   TX " << config.tx_bytes_per_cycle << " B/cycle  |  RX "
              << config.rx_bytes_per_cycle << " B/cycle  |  SRAM " << config.sram.bytes_per_cycle
              << " B/cycle (" << count(config.sram.capacity_bytes) << " B)\n";
    if (fixture == "toy") {
        std::cout << "Reference   x = ";
        print_vector(x);
        std::cout << "    z = ";
        print_vector(reference.z);
        std::cout << "    y = ";
        print_vector(reference.y);
        std::cout << '\n';
    }

    const auto base_cycles = baseline.finished_cycle.value_or(0);
    const auto base_bytes = baseline.sram.bytes_read() + baseline.sram.bytes_written();
    std::vector<Row> latency{{"Schedule", "Cycles", "Change vs A", "Speedup", "Down start", "Gate/Up end", "Check"}};
    std::vector<Row> traffic{{"Schedule", "SRAM read", "SRAM write", "SRAM total", "SRAM vs A", "TX", "RX"}};
    std::vector<Row> activity{{"Schedule", "Engine avg", "Vector", "SRAM", "TX", "RX", "Overlap", "Peak z slots"}};

    for (const auto& run : runs) {
        const auto& soc = *run.model;
        const auto& stats = soc.die.stats();
        const auto cycles = soc.finished_cycle.value_or(0);
        const auto read = soc.sram.bytes_read(), written = soc.sram.bytes_written();
        const auto busy = measure_activity(run.trace);
        const bool compare = run.policy != Schedule::A && run.passed && runs.front().passed;
        if (run.policy == Schedule::A && run.passed) {
            std::cout << "Compute     " << timing.cycles_per_slice << " cycles/slice + "
                      << timing.startup_cycles << "/command  |  " << count(busy.engine)
                      << " total engine cycles\n";
        }
        latency.push_back({std::string(run.name) + "  " + run.description,
                           cycles ? count(cycles) : "-",
                           compare ? difference(cycles, base_cycles) : "-",
                           compare && cycles ? decimal(double(base_cycles) / cycles, 3) + "x" : "-",
                           stats.first_down_start ? count(*stats.first_down_start) : "-",
                           count(stats.last_projection_end), run.passed ? "PASS" : "FAIL"});
        traffic.push_back({run.name, count(read), count(written), count(read + written),
                           compare ? difference(read + written, base_bytes) : "-",
                           count(soc.tx.bytes_transferred()), count(soc.rx.bytes_transferred())});
        activity.push_back({run.name, percent(busy.engine, double(cycles) * config.engines),
                            percent(busy.vector, cycles), percent(busy.sram, cycles),
                            percent(busy.tx, cycles), percent(busy.rx, cycles),
                            count(busy.overlap), count(stats.peak_z_slots)});
    }
    print_table("Latency from x read to y write (cycles)  |  Speedup relative to A", latency);
    print_table("SRAM and chiplet traffic (bytes)", traffic);
    print_table("Resource utilization  |  Overlap = cycles with RX and any engine busy", activity);
    std::cout << "\nChecks      " << count(d) << " outputs vs C++ reference  |  Traffic, commands, queue drain\n";
}
