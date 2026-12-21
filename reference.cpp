#include "ffn.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

using Int8Limits = std::numeric_limits<std::int8_t>;
using Int16Limits = std::numeric_limits<std::int16_t>;
using Int32Limits = std::numeric_limits<std::int32_t>;

std::vector<std::int64_t> matvec_raw(
    const Matrix& w,
    const std::vector<std::int8_t>& x)
{
    if (w.rows == 0 || w.cols == 0 ||
        w.rows > std::numeric_limits<std::size_t>::max() / w.cols) {
        throw std::invalid_argument("Invalid matrix dimensions");
    }
    if (w.values.size() != w.rows * w.cols) {
        throw std::invalid_argument("Weight count does not match matrix dimensions");
    }
    if (x.size() != w.cols) {
        throw std::invalid_argument("Input length must match matrix column count");
    }

    std::vector<std::int64_t> result(w.rows);

    for (std::size_t row = 0; row < w.rows; ++row) {
        const std::size_t row_start = row * w.cols;
        std::int64_t sum = 0;

        for (std::size_t col = 0; col < w.cols; ++col) {
            const auto weight = w.values[row_start + col];
            sum += static_cast<std::int64_t>(weight) * x[col];
        }

        result[row] = sum;
    }

    return result;
}


std::int16_t clamp_projection(std::int64_t sum) {
    return static_cast<std::int16_t>(
        std::clamp<std::int64_t>(sum, Int16Limits::min(), Int16Limits::max()));
}

namespace {
double silu(double g) {
    if (g >= 0.0) {
        return g / (1.0 + std::exp(-g));
    }
    const double e = std::exp(g);
    return g * e / (1.0 + e);
}
} // namespace

std::int8_t silu_mul_value(std::int16_t g, std::int16_t u) {
    const double rounded = std::round(silu(g) * u);
    return static_cast<std::int8_t>(
        std::clamp<double>(rounded, Int8Limits::min(), Int8Limits::max()));
}

FfnResult run_reference(const Matrix& gate, const Matrix& up,
                        const Matrix& down, const std::vector<std::int8_t>& x) {
    if (gate.rows != up.rows || down.cols != gate.rows || down.rows != x.size()) {
        throw std::invalid_argument("Incompatible FFN dimensions");
    }

    const auto raw_g = matvec_raw(gate, x);
    const auto raw_u = matvec_raw(up, x);
    FfnResult result;

    for (std::size_t i = 0; i < raw_g.size(); ++i) {
        const auto g = clamp_projection(raw_g[i]);
        const auto u = clamp_projection(raw_u[i]);

        result.g.push_back(g);
        result.u.push_back(u);
        result.z.push_back(silu_mul_value(g, u));
    }

    for (const auto sum : matvec_raw(down, result.z)) {
        if (sum < Int32Limits::min() || sum > Int32Limits::max()) {
            throw std::overflow_error("Down output exceeds INT32");
        }
        result.y.push_back(static_cast<std::int32_t>(sum));
    }

    return result;
}
