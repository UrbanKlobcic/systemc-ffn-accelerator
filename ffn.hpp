#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct Matrix {
    std::size_t rows;
    std::size_t cols;
    std::vector<std::int8_t> values;
};

bool valid_weight_storage(const Matrix& weights);

std::vector<std::int64_t> matvec_raw(
    const Matrix& w,
    const std::vector<std::int8_t>& x);

struct FfnResult {
    std::vector<std::int16_t> g;
    std::vector<std::int16_t> u;
    std::vector<std::int8_t> z;
    std::vector<std::int32_t> y;
};

// Expose the intermediate vectors as well as y for comparison with the tiled model.
FfnResult run_reference(const Matrix& gate, const Matrix& up,
                        const Matrix& down, const std::vector<std::int8_t>& x);

FfnResult run_tiled(const Matrix& gate, const Matrix& up, const Matrix& down,
                    const std::vector<std::int8_t>& x,
                    std::size_t feature_tile_size, std::size_t row_group_size);

std::vector<std::int32_t> compute_down_partial_sums(
    const Matrix& down_weights,
    const std::vector<std::int8_t>& z_tile,
    std::size_t starting_col,
    std::size_t starting_row,
    std::size_t num_rows);

std::int16_t clamp_projection(std::int64_t sum);
std::int8_t silu_mul_value(std::int16_t g, std::int16_t u);

std::vector<std::int16_t> matvec_tiled(
    const Matrix& weights, const std::vector<std::int8_t>& x,
    std::size_t starting_row, std::size_t num_rows);

std::vector<std::int8_t> silu_mul_tile(
    const std::vector<std::int16_t>& g, const std::vector<std::int16_t>& u);

void accumulate_down_partial(std::vector<std::int32_t>& y, std::size_t starting_row,
                             const std::vector<std::int32_t>& partial);
