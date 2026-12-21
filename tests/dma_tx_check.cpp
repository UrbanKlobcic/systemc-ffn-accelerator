#include "dma_router.hpp"
#include "link.hpp"
#include <iostream>

SC_MODULE(DmaTxCheck) {
    // At addresses 1..2: x = [1, 2]. At 3..6: z = [0, 4, -1, -2].
    SharedSram sram{"sram", {}, SramBytes{0xee, 1, 2, 0, 4, 0xff, 0xfe}};
    LinkDirection tx{"tx", 32};
    DmaRouter dma{"dma"};
    bool passed = false;

    Cycle wait_for_read_bytes(std::uint64_t total) {
        while (sram.bytes_read() < total) {
            wait(sram.completed.data_written_event());
        }
        return current_cycle();
    }

    void run() {
        dma.tx_reads.write({10, PacketKind::input_x, 1, 2, 0});
        dma.tx_reads.write({11, PacketKind::z,       5, 2, 2});

        const Cycle x_read = wait_for_read_bytes(2);
        const Cycle z_read = wait_for_read_bytes(4);

        const auto x = tx.delivered.read();
        const Cycle x_arrival = current_cycle();
        const auto z = tx.delivered.read();
        const Cycle z_arrival = current_cycle();

        using I8 = std::vector<std::int8_t>;
        const bool x_ok = x.id == 10 && x.kind == PacketKind::input_x
                       && x.first_feature == 0 && x.values == TileValues{I8{1, 2}};
        const bool z_ok = z.id == 11 && z.kind == PacketKind::z
                       && z.first_feature == 2 && z.values == TileValues{I8{-1, -2}};
        const auto tx_bytes = x.payload_bytes() + z.payload_bytes();

        passed = x_ok && z_ok && x_read == 2 && z_read == 4
              && x_arrival == 5 && z_arrival == 8
              && sram.bytes_written() == 0 && sram.bytes_read() == 4 && tx_bytes == 4;

        std::cout << "SRAM reads complete at " << x_read << ", " << z_read << '\n'
                  << "TX packets arrive at " << x_arrival << ", " << z_arrival << '\n'
                  << "SRAM read bytes=" << sram.bytes_read() << " TX bytes=" << tx_bytes << '\n';
        sc_core::sc_stop();
    }

    SC_CTOR(DmaTxCheck) {
        dma.to_sram(sram.requests);
        dma.from_sram(sram.completed);
        dma.to_tx(tx.requests);
        SC_THREAD(run);
    }
};

int sc_main(int, char*[]) {
    DmaTxCheck test{"test"};
    sc_core::sc_start(cycles_to_time(25));
    std::cout << (test.passed ? "PASS\n" : "FAIL\n");
    return test.passed ? 0 : 1;
}
