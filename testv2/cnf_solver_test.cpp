#include "logic/CnfSolver.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

using pred::logic::CnfSolver;

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::cerr << __LINE__ << ": " << #condition << '\n'; \
        std::exit(1); \
    } \
} while (0)

int main() {
    CnfSolver empty;
    CHECK(empty.satisfiable({}) == true);
    empty.clause({});
    CHECK(empty.satisfiable({}) == false);

    // Each three-literal clause forbids exactly one input assignment.
    // Check every subset, including UNSAT and a single late counterexample.
    for (int forbidden = 0; forbidden < 256; ++forbidden) {
        CnfSolver solver(3);
        for (int i = 0; i < 8; ++i) {
            if (forbidden & (1 << i))
                solver.clause({i & 1 ? -1 : 1, i & 2 ? -2 : 2, i & 4 ? -3 : 3});
        }
        CHECK(!solver.satisfiable({}, 0).has_value());
        for (int mask = 0; mask < 8; ++mask) {
            for (int bits = 0; bits < 8; ++bits) {
                if (bits & ~mask) continue;
                std::vector<int> assumptions;
                for (int v = 0; v < 3; ++v) {
                    if (mask & (1 << v))
                        assumptions.push_back(bits & (1 << v) ? v + 1 : -(v + 1));
                }
                bool possible = false;
                for (int i = 0; i < 8; ++i)
                    if ((i & mask) == bits && !(forbidden & (1 << i))) possible = true;
                const auto limited = solver.satisfiable(assumptions, 2);
                CHECK(!limited || *limited == possible);
                CHECK(solver.satisfiable(assumptions) == possible);
            }
        }
    }

    // Independent decisions precede two incompatible pairs of arms.
    // The bounded path must report unknown. The exact path can refute
    // both polarities of the final guard by propagation alone.
    CnfSolver fanin(30);
    for (int i = 1; i <= 28; i += 2) {
        fanin.clause({-i, i + 1});
        fanin.clause({i, -(i + 1)});
    }
    for (int x : {-29, 29}) for (int y : {-30, 30}) fanin.clause({x, y});
    CHECK(!fanin.satisfiable({}, 8).has_value());
    CHECK(fanin.satisfiable({}) == false);
    CHECK(!fanin.satisfiable({}, 8).has_value());

    // Backtracking must restore the prefix skipped on the positive branch.
    CnfSolver mixed(4);
    mixed.clause({-1, 2, -3});
    mixed.clause({1, 2});
    mixed.clause({-2, 3});
    mixed.clause({-2, -3});
    mixed.clause({-1, 4});
    CHECK(mixed.satisfiable({}, 8) == true);
    CHECK(mixed.satisfiable({-4}) == false);
    CHECK(mixed.satisfiable({1, -2, -3, 4}) == true);

    CnfSolver gates(6);
    gates.logicalNot(3, 1);
    gates.logicalAnd(4, 1, 2);
    gates.logicalOr(5, 3, 4);
    gates.clause({6});
    CHECK(gates.satisfiable({-6}) == false);
    CHECK(gates.satisfiable({1, -1}) == false);
    for (int a : {-1, 1}) for (int b : {-2, 2}) {
        const int expected = a < 0 || b > 0 ? 5 : -5;
        CHECK(gates.satisfiable({a, b, expected}) == true);
        CHECK(gates.satisfiable({a, b, -expected}) == false);
    }
}
