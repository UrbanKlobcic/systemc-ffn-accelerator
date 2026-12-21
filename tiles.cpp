#include "ffn.hpp"

#include <limits>
#include <algorithm>
#include <stdexcept>

using Int32Limits = std::numeric_limits<std::int32_t>;
using SizeLimits = std::numeric_limits<std::size_t>;

bool valid_weight_storage(const Matrix& w) {
    return w.rows != 0 && w.cols != 0 &&
           w.rows <= SizeLimits::max() / w.cols &&
           w.values.size() == w.rows * w.cols;
}

std::vector<std::int16_t> matvec_tiled(
    const Matrix& weights, const std::vector<std::int8_t>& x,
    std::size_t starting_row, std::size_t num_rows)
{
    if (!valid_weight_storage(weights) || x.size() != weights.cols) {
        throw std::invalid_argument("Invalid projection matrix or input length");
    }
    if (num_rows == 0 || starting_row >= weights.rows ||
        num_rows > weights.rows - starting_row) {
        throw std::out_of_range("Invalid projection row range");
    }

    std::vector<std::int16_t> tile(num_rows);

    for (std::size_t i = 0; i < num_rows; ++i) {
        const auto row_start = (starting_row + i) * weights.cols;
        std::int64_t sum = 0;

        for (std::size_t j = 0; j < x.size(); ++j) {
            sum += static_cast<std::int64_t>(weights.values[row_start + j]) * x[j];
        }

        tile[i] = clamp_projection(sum);
    }

    return tile;
}

std::vector<std::int8_t> silu_mul_tile(
    const std::vector<std::int16_t>& g, const std::vector<std::int16_t>& u)
{
    if (g.empty() || g.size() != u.size()) {
        throw std::invalid_argument("Expected matching, nonempty Gate and Up tiles");
    }

    std::vector<std::int8_t> z(g.size());
    for (std::size_t i = 0; i < g.size(); ++i) {
        z[i] = silu_mul_value(g[i], u[i]);
    }
    return z;
}

std::vector<std::int32_t> compute_down_partial_sums(
    const Matrix& down_weights,
    const std::vector<std::int8_t>& z_tile,
    std::size_t starting_col,
    std::size_t starting_row,
    std::size_t num_rows)
{
    if (!valid_weight_storage(down_weights)) {
        throw std::invalid_argument("Invalid Down matrix");
    }

    if (z_tile.empty() || starting_col >= down_weights.cols ||
        z_tile.size() > down_weights.cols - starting_col) {
        throw std::out_of_range("Invalid feature tile");
    }
    if (num_rows == 0 || starting_row >= down_weights.rows ||
        num_rows > down_weights.rows - starting_row) {
        throw std::out_of_range("Invalid output row group");
    }

    std::vector<std::int32_t> partial(num_rows);

    for (std::size_t r = 0; r < num_rows; ++r) {
        const auto start = (starting_row + r) * down_weights.cols + starting_col;
        std::int64_t sum = 0;

        for (std::size_t j = 0; j < z_tile.size(); ++j) {
            sum += static_cast<std::int64_t>(down_weights.values[start + j]) * z_tile[j];
        }

        if (sum < Int32Limits::min() || sum > Int32Limits::max()) {
            throw std::overflow_error("Down contribution exceeds INT32");
        }
        partial[r] = static_cast<std::int32_t>(sum);
    }

    return partial;
}

void accumulate_down_partial(std::vector<std::int32_t>& y, std::size_t starting_row,
                             const std::vector<std::int32_t>& partial) {
    if (partial.empty() || starting_row >= y.size() ||
        partial.size() > y.size() - starting_row) {
        throw std::out_of_range("Down partial does not fit the output rows");
    }

    for (std::size_t i = 0; i < partial.size(); ++i) {
        const auto next = static_cast<std::int64_t>(y[starting_row + i]) + partial[i];
        if (next < Int32Limits::min() || next > Int32Limits::max()) {
            throw std::overflow_error("Down accumulator exceeds INT32");
        }
    }

    for (std::size_t i = 0; i < partial.size(); ++i) {
        y[starting_row + i] += partial[i];
    }
}

FfnResult run_tiled(const Matrix& gate, const Matrix& up, const Matrix& down,
                    const std::vector<std::int8_t>& x,
                    std::size_t feature_tile_size, std::size_t row_group_size)
{
    if (feature_tile_size == 0 || row_group_size == 0) {
        throw std::invalid_argument("Tile and row group sizes must be positive");
    }
    if (!valid_weight_storage(gate) || !valid_weight_storage(up) ||
        !valid_weight_storage(down)) {
        throw std::invalid_argument("Invalid FFN weight storage");
    }
    if (gate.cols != x.size() || up.cols != x.size() || gate.rows != up.rows ||
        down.cols != gate.rows || down.rows != x.size()) {
        throw std::invalid_argument("Incompatible FFN dimensions");
    }

    FfnResult result;
    result.g.reserve(gate.rows);
    result.u.reserve(gate.rows);
    result.z.reserve(gate.rows);
    result.y.assign(down.rows, 0);

    // A feature selects a row of Gate and Up and a column of Down.
    std::size_t first_feature = 0;
    while (first_feature < gate.rows) {
        const auto feature_count = std::min(feature_tile_size, gate.rows - first_feature);

        const auto g = matvec_tiled(gate, x, first_feature, feature_count);
        const auto u = matvec_tiled(up, x, first_feature, feature_count);
        const auto z = silu_mul_tile(g, u);

        // Save the intermediate values so the testbench can check them.
        result.g.insert(result.g.end(), g.begin(), g.end());
        result.u.insert(result.u.end(), u.begin(), u.end());
        result.z.insert(result.z.end(), z.begin(), z.end());

        // Reuse this z tile for each group of Down output rows.
        std::size_t first_row = 0;
        while (first_row < down.rows) {
            const auto row_count = std::min(row_group_size, down.rows - first_row);

            const auto partial =
                compute_down_partial_sums(down, z, first_feature, first_row, row_count);

            accumulate_down_partial(result.y, first_row, partial);

            first_row += row_count;
        }
        first_feature += feature_count;
    }

    return result;
}
