#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <vector>

namespace pred::logic {

// Small DPLL solver for Boolean DAGs. Literals are signed, one-based indices.
// All decisions live on a trail so even exhaustive checks use linear space.
class CnfSolver {
    std::vector<std::vector<int>> clauses_;
    std::vector<std::vector<std::size_t>> occurrences_;
    std::vector<int> unit_literals_;
    std::vector<std::int8_t> assigned_;
    std::vector<int> trail_;
    std::size_t propagation_cursor_ = 0;
    int atom_base_ = 0;

    static std::size_t literalIndex(int literal) {
        const auto variable = static_cast<std::size_t>(literal > 0 ? literal : -literal);
        return 2 * variable + (literal < 0);
    }
    bool has_empty_clause_ = false;

    bool assign(int literal) {
        const auto variable = static_cast<std::size_t>(literal > 0 ? literal : -literal);
        const std::int8_t value = literal > 0 ? 1 : 0;
        if (assigned_[variable] != -1) return assigned_[variable] == value;
        assigned_[variable] = value;
        trail_.push_back(literal);
        return true;
    }
    void undo(std::size_t mark) {
        while (trail_.size() > mark) {
            const int literal = trail_.back();
            assigned_[static_cast<std::size_t>(literal > 0 ? literal : -literal)] = -1;
            trail_.pop_back();
        }
        propagation_cursor_ = mark;
    }
    bool propagate() {
        while (propagation_cursor_ < trail_.size()) {
            const int assigned_literal = trail_[propagation_cursor_++];
            // Only clauses losing a literal can become unit or conflicting.
            for (std::size_t clause_id : occurrences_[literalIndex(-assigned_literal)]) {
                const auto& clause = clauses_[clause_id];
                bool satisfied = false;
                int unassigned = 0;
                int last = 0;
                for (int literal : clause) {
                    const std::int8_t value = assigned_[static_cast<std::size_t>(literal > 0 ? literal : -literal)];
                    if (value == -1) { ++unassigned; last = literal; }
                    else if ((value == 1) == (literal > 0)) { satisfied = true; break; }
                }
                if (satisfied) continue;
                if (!unassigned) return false;
                if (unassigned == 1) {
                    if (!assign(last)) return false;
                }
            }
        }
        return true;
    }

    // Probe both polarities at the root. In particular, when every arm of
    // a join is false, an impossible common guard can be ruled out without
    // branching on the many independent predicates feeding that guard.
    bool probeRoot() {
        if (!propagate()) return false;
        for (std::size_t v = 1; v < assigned_.size(); ++v) {
            if (assigned_[v] != -1) continue;
            const auto mark = trail_.size();
            const int variable = static_cast<int>(v);
            for (int literal : {variable, -variable}) {
                assign(literal);
                const bool possible = propagate();
                undo(mark);
                if (!possible) {
                    if (!assign(-literal) || !propagate()) return false;
                    break;
                }
            }
        }
        return true;
    }

    int chooseVariable(std::size_t& first) const {
        int choice = 0;
        std::size_t shortest = static_cast<std::size_t>(-1);
        // Satisfied clauses stay satisfied down this path. Backtracking
        // restores the prefix along with the assignment trail.
        for (std::size_t i = first; i < clauses_.size(); ++i) {
            const auto& clause = clauses_[i];
            bool satisfied = false;
            std::size_t remaining = 0;
            int candidate = 0;
            for (int literal : clause) {
                const int variable = literal > 0 ? literal : -literal;
                const std::int8_t value = assigned_[static_cast<std::size_t>(variable)];
                if (value == -1) {
                    ++remaining;
                    if (!candidate || variable > atom_base_) candidate = variable;
                } else if ((value == 1) == (literal > 0)) {
                    satisfied = true;
                    break;
                }
            }
            if (satisfied) {
                if (i == first) ++first;
                continue;
            }
            // After propagation no unresolved clause has fewer than two
            // free literals. Preserve the first shortest clause tie-break.
            if (remaining == 2) return candidate;
            if (remaining < shortest) {
                shortest = remaining;
                choice = candidate;
            }
        }
        return choice;
    }

    std::optional<bool> search(std::optional<std::size_t> budget) {
        struct Decision { std::size_t mark, first; int variable; };
        std::size_t first = 0;
        std::vector<Decision> pending;
        for (;;) {
            if (budget) {
                if (!*budget) return std::nullopt;
                --*budget;
            }
            if (propagate()) {
                const int choice = chooseVariable(first);
                if (!choice) return true;
                pending.push_back({trail_.size(), first, choice});
                assign(choice);
            } else {
                if (pending.empty()) return false;
                const auto decision = pending.back();
                pending.pop_back();
                undo(decision.mark);
                first = decision.first;
                assign(-decision.variable);
            }
        }
    }

public:
    // Prefer atoms (indices above atom_base) when splitting a shortest clause.
    explicit CnfSolver(std::size_t variables = 0, int atom_base = 0)
        : occurrences_(2 * (variables + 1)), assigned_(variables + 1, -1), atom_base_(atom_base) {}

    void clause(std::initializer_list<int> literals) {
        if (!literals.size()) {
            has_empty_clause_ = true;
            return;
        }
        clauses_.emplace_back(literals);
        if (literals.size() == 1) unit_literals_.push_back(*literals.begin());
        const std::size_t clause_id = clauses_.size() - 1;
        for (int literal : literals)
            occurrences_[literalIndex(literal)].push_back(clause_id);
    }

    void logicalNot(int out, int child) {
        clause({-out, -child});
        clause({out, child});
    }
    void logicalAnd(int out, int left, int right) {
        clause({-out, left});
        clause({-out, right});
        clause({out, -left, -right});
    }
    void logicalOr(int out, int left, int right) {
        clause({out, -left});
        clause({out, -right});
        clause({-out, left, right});
    }

    // A missing budget requests an exact decision. A spent budget returns
    // unknown, never an unsatisfiability proof. Retain clauses between calls.
    std::optional<bool> satisfiable(const std::vector<int>& assumptions,
                                    std::optional<std::size_t> budget = std::nullopt) {
        if (has_empty_clause_) return false;
        for (int literal : unit_literals_)
            if (!assign(literal)) { undo(0); return false; }
        for (int literal : assumptions)
            if (!assign(literal)) { undo(0); return false; }
        // Keep budgeted optimization queries on their original decision
        // order. A probe can prove conflict, never satisfiability.
        if (!budget && !probeRoot()) { undo(0); return false; }
        const auto result = search(budget);
        undo(0);
        return result;
    }
};

} // namespace pred::logic
