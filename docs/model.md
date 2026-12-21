# From one token to 342 commands

The default workload represents a single token passing through the feed-forward block of one decoder layer. The simulation initializes the weight matrices on the compute-memory die and the input in shared SRAM. It measures latency from the first input read through the final output write.

![The 896-element input feeds Gate and Up. The vector unit combines both projections before Down maps 4,864 features back to 896 outputs.](figures/ffn.svg)

## Gate and Up

The two projections use different 4,864 × 896 weight matrices and the same 896-element input. Each command selects 128 rows and consumes the entire input. The timing model counts seven 128 × 128 slices per command. The [C++ tile function](../tiles.cpp) computes each full dot product before clamping to INT16.

![Seven slices of x line up with seven blocks in each highlighted row group of Gate and Up.](figures/gate-up-tiles.svg)

The digital vector unit matches Gate and Up values for the same feature indices. It evaluates `SiLU(g) × u` element by element, rounds the product and saturates it to INT8. This produces a tile of the intermediate vector `z`.

## Down

Rows 1,152–1,279 of Gate and Up produce the features that multiply **columns 1,152–1,279 of Down**. The compute die keeps that tile until all seven groups of 128 output rows have consumed it. Each group returns 128 INT32 partial sums. The vector unit adds them to the matching output rows.

![One highlighted z tile contributes to all seven groups of Down output rows.](figures/down-tiles.svg)

There are 38 feature tiles and seven output row groups. The engine executes 38 Gate, 38 Up and 266 Down commands, for a total of 342.

## Scheduling and overlap

![Schedule A stores all three intermediates, B stores only z, and C streams z directly.](figures/schedules.svg)

In Schedule C, the engine can start Down while the receive link is returning the next Gate tile. During cycles 253 through 262 in the full workload, the same engine that just produced Gate for tile 1 computes a Down contribution for tile 0. The return link transports the previous Gate result concurrently.

![The resource timeline highlights ten cycles when RX and the matrix-vector engine are active together.](figures/overlap.svg)

Reproduce the timeline and the ten hardware configurations used for the [bandwidth sweep](../results/rx_bandwidth_sweep.csv) from the repository root.

```bash
./build/ffn_compare --trace build/full-c.csv
for engines in 1 2; do
    for rx in 8 16 32 64 128; do
        ./build/ffn_compare --engines "$engines" --rx "$rx" --csv > "build/run-$engines-$rx.csv"
    done
done
```

The [resource breakdown](../results/baseline_resource_cycles.csv) counts each simulated cycle once across four categories. They are engine only, receive link only, both, and neither. The vector unit, SRAM and transmit link can still be active while both the engine and receive link are idle.

## Default timing model

| Resource | Service time |
| --- | --- |
| [Compute engine](../sim/compute.cpp) | 2 cycles per command plus 8 cycles per logical 128 × 128 slice |
| [TX and RX](../sim/link.cpp) | Independent links, each taking 2 cycles per packet plus 1 cycle per 32 bytes, rounded up |
| [Shared SRAM](../sim/sram.cpp) | One 64 KiB port taking 1 startup cycle plus 1 cycle per 32 bytes, rounded up |
| [Vector unit](../sim/vector_unit.cpp) | 16 shared lanes, with 2 startup cycles for gating and 1 for accumulation |

A full Gate or Up tile takes 58 engine cycles. A 128 × 128 Down group takes 10. The full workload therefore occupies one engine for 7,068 cycles. Waiting for input data or space in a queue can extend the overall latency. The [SystemC timing helpers](../sim/timing.hpp) convert cycle counts into simulation time.
