# SystemC Transformer FFN Accelerator

A C++17 and SystemC model of a tiled accelerator for one Transformer feed-forward network (FFN) block. It compares three ways to move intermediate values between a digital SoC and a compute-memory die during single-token decoding.

**Does reducing SRAM traffic always reduce latency?** In the default simulation, storing only the gated vector reduced SRAM traffic by 73.3% but took 52 more cycles. Streaming tiles directly to the compute die let the Down projection start earlier and reduced latency by **25.8%**.

[Project presentation (PowerPoint)](project_presentation.pptx) · [Architecture and tiling](docs/model.md) · [Bandwidth sweep](results/rx_bandwidth_sweep.csv)

![The digital SoC sends activations to the compute-memory die and receives projection tiles and partial sums.](docs/figures/architecture.svg)

## Results

The default run uses one matrix-vector engine, 16 vector lanes, two intermediate tile slots and 32 bytes per cycle in each link direction. All three schedules execute 13,074,432 multiply-accumulates and match all 896 outputs of the C++ reference.

| Schedule | Intermediates stored in SRAM | First Down cycle | Total cycles | SRAM traffic | Engine utilization |
| --- | --- | ---: | ---: | ---: | ---: |
| A | Gate, Up and z | 5,376 | 10,296 | 53,120 B | 68.6% |
| B | z only | 5,428 | 10,348 | 14,208 B | 68.3% |
| C | None | 253 | 7,642 | 4,480 B | 92.5% |

Schedule B waits for each gated tile to reach SRAM before issuing the next Gate/Up pair. Like A, it waits for the entire gated vector before starting Down. C can start Down as soon as the first tile arrives and the engine is free. The engine and the return link are busy together for 5,165 cycles in C, compared with 3,400 in A.

The schedules transfer the same number of bytes over the links. The **91.6% reduction** from A to C applies to shared SRAM reads and writes.

![Latency across five receive bandwidths and a breakdown of concurrent engine and receive activity.](results/ffn_performance.png)

## Build and run

Tested on Ubuntu 24.04 with GCC 13 and SystemC 2.3.4. The build uses CMake and pkg-config. Python 3 enables the trace test.

```bash
sudo apt install build-essential cmake pkg-config libsystemc-dev python3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/ffn_compare
```

The executable runs all three schedules, prints timing and traffic tables, and returns a nonzero exit code if a check fails. No model download is required.

### Try an experiment

```bash
# Follow the hand-calculated input [1, 2] through to output [-3, 8].
./build/ffn_compare --case toy

# Compare two engines with a constrained return link.
./build/ffn_compare --engines 2 --rx 8

# Stress backpressure with uneven tiles and minimal buffering.
./build/ffn_compare --case ragged --engines 4 --rx 1 --depth 1 --z-slots 1

# Save the three summary rows and the detailed Schedule C timeline.
./build/ffn_compare --csv --trace build/schedule-c.csv > build/summary.csv
```

Use `./build/ffn_compare --help` for all options. The [example trace](results/schedule_c_overlap.csv) comes from the smaller `--case overlap` workload.

## Scope and implementation

The full workload uses the [Qwen2-0.5B FFN dimensions](https://huggingface.co/Qwen/Qwen2-0.5B/blob/main/config.json) with deterministic synthetic INT8 inputs and weights. The model covers one SwiGLU FFN block. Attention, normalization, residual connections, weight loading and the rest of the language model are outside its scope. The timing parameters are modeling assumptions. All reported cycles and utilization figures come from simulation.

| Where to start | What to look for |
| --- | --- |
| [Simulation entry point](sim/main.cpp) | Workload generation, configuration and end-to-end checks |
| [SoC](sim/soc.cpp) and [schedules](sim/schedules.cpp) | Concurrent workers, RX routing, dependencies and backpressure |
| [Compute die](sim/compute_die.cpp) and [engine](sim/compute.cpp) | Retained inputs, command dispatch and slice timing |
| [Vector unit](sim/vector_unit.cpp), [DMA](sim/dma_router.cpp), [SRAM](sim/sram.cpp) and [links](sim/link.cpp) | Shared resources and data movement |
| [Untiled reference](reference.cpp) and [tiled arithmetic](tiles.cpp) | Numerical behavior and accumulation |
| [Tests](tests/) | Module timing, bounded queues, partial tiles and trace ordering |
