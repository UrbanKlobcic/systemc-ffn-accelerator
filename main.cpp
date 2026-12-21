#include "ffn.hpp"

#include <iostream>

template <typename T>
bool check(const char* name, const std::vector<T>& actual,
           const std::vector<T>& expected) {
    std::cout << name << " =";
    for (T value : actual) {
        std::cout << ' ' << +value;
    }
    const bool ok = actual == expected;
    std::cout << (ok ? "  OK\n" : "  MISMATCH\n");
    return ok;
}

bool check_result(const FfnResult& actual, const FfnResult& expected) {
    return check("tiled g", actual.g, expected.g) &&
           check("tiled u", actual.u, expected.u) &&
           check("tiled z", actual.z, expected.z) &&
           check("tiled y", actual.y, expected.y);
}

int main() {
    const std::vector<std::int8_t> x{1, 2};

    const Matrix gate{4, 2, {0, 0,  0, 1,  0, -1,  1,  0}};
    const Matrix up  {4, 2, {1, 1,  0, 1,  0,  2, -1, -1}};
    const Matrix down{2, 4, {1, 2, 3, 4, 4, 3, 2, 1}};

    const auto result = run_reference(gate, up, down, x);

    // Check the reference against the hand-calculated example.
    const bool ok = check("g", result.g, {0, 2, -2, 1}) &&
                    check("u", result.u, {3, 2, 4, -3}) &&
                    check("z", result.z, {0, 4, -1, -2}) &&
                    check("y", result.y, {-3, 8});

    if (!ok) {
        return 1;
    }

    const auto g0 = matvec_tiled(gate, x, 0, 2);
    const auto u0 = matvec_tiled(up, x, 0, 2);
    const auto z0 = silu_mul_tile(g0, u0);

    if (!check("g0", g0, {0, 2}) || !check("u0", u0, {3, 2}) ||
        !check("z0", z0, {0, 4})) {
        return 1;
    }

    auto running = compute_down_partial_sums(down, z0, 0, 0, down.rows);
    if (!check("after tile 0", running, {8, 12})) {
        return 1;
    }

    const auto g1 = matvec_tiled(gate, x, 2, 2);
    const auto u1 = matvec_tiled(up, x, 2, 2);
    const auto z1 = silu_mul_tile(g1, u1);

    if (!check("g1", g1, {-2, 1}) || !check("u1", u1, {4, -3}) ||
        !check("z1", z1, {-1, -2})) {
        return 1;
    }

    const auto partial = compute_down_partial_sums(down, z1, z0.size(), 0, down.rows);
    if (!check("tile 1 contribution", partial, {-11, -4})) {
        return 1;
    }

    for (std::size_t r = 0; r < running.size(); ++r) {
        running[r] += partial[r];
    }

    if (!check("tiled y", running, result.y)) {
        return 1;
    }

    // Run the original toy case through the general loops.
    const auto toy = run_tiled(gate, up, down, x, 2, 1);
    if (!check_result(toy, result)) {
        return 1;
    }

    // Exercise both short final groups.
    const std::vector<std::int8_t> tail_x{0, 0, 0, 0, 2};
    Matrix tail_gate{7, 5, std::vector<std::int8_t>(7 * 5, 0)};
    Matrix tail_up = tail_gate;
    Matrix tail_down{5, 7, std::vector<std::int8_t>(5 * 7, 0)};

    tail_gate.values.back() = 1;
    tail_up.values.back() = 2;
    tail_down.values.back() = 3;

    const auto expected = run_reference(tail_gate, tail_up, tail_down, tail_x);
    const auto actual = run_tiled(tail_gate, tail_up, tail_down, tail_x, 3, 2);

    const bool tail_ok = check_result(actual, expected) &&
                         check("hand-checked tail y", actual.y, {0, 0, 0, 0, 21});
    return tail_ok ? 0 : 1;
}
