#include "sram.hpp"
#include <iostream>

SC_MODULE(SramCheck) {
    SharedSram sram{"sram"};
    bool passed = false;

    void run() {
        constexpr std::size_t address = 256;
        SramBytes pattern(128);
        for (std::size_t i = 0; i < pattern.size(); ++i) {
            pattern[i] = static_cast<std::uint8_t>(i + 1);
        }

        sram.requests.write({1, address, SramWrite{pattern}});
        sram.requests.write({2, address, SramRead{pattern.size()}});
        const auto written = sram.completed.read();
        const auto full = sram.completed.read();

        sram.requests.write({3, address + 7, SramRead{33}});
        const auto slice = sram.completed.read();
        const SramBytes expected_slice(pattern.begin() + 7, pattern.begin() + 40);

        const bool write_ok = written.id == 1 && written.start_cycle == 0
                           && written.end_cycle == 5 && written.read_data.empty();
        const bool full_ok = full.id == 2 && full.start_cycle == 5
                          && full.end_cycle == 10 && full.read_data == pattern;
        const bool slice_ok = slice.id == 3 && slice.start_cycle == 10
                           && slice.end_cycle == 13 && slice.read_data == expected_slice;

        passed = write_ok && full_ok && slice_ok
              && sram.bytes_written() == 128 && sram.bytes_read() == 161;

        std::cout << "write " << written << '\n'
                  << "read  " << full << '\n'
                  << "read  " << slice << '\n'
                  << "bytes written=" << sram.bytes_written()
                  << " read=" << sram.bytes_read() << '\n';
        sc_core::sc_stop();
    }

    SC_CTOR(SramCheck) { SC_THREAD(run); }
};

int sc_main(int, char*[]) {
    SramCheck test{"test"};
    sc_core::sc_start(cycles_to_time(30));
    std::cout << (test.passed ? "PASS\n" : "FAIL\n");
    return test.passed ? 0 : 1;
}
