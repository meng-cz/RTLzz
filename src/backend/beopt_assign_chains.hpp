#pragma once

#include "backend/beir.hpp"

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pred::beir::opt {

namespace assign_chain_detail {

inline bool foldSameGuardMux(Operation& op, const Program& program) {
    if (op.kind != OperationKind::Ite || op.operands.size() != 3) return false;

    const Operation* then_driver = program.driverOf(op.operands[1]);
    if (then_driver && then_driver->kind == OperationKind::Ite &&
        then_driver->operands.size() == 3 &&
        identicalOperand(op.operands[0], then_driver->operands[0])) {
        if (identicalOperand(op.operands[1], then_driver->operands[1])) return false;
        op.operands[1] = then_driver->operands[1];
        op.debug.reason = "folded same-guard mux chain through true branch";
        return true;
    }

    const Operation* else_driver = program.driverOf(op.operands[2]);
    if (else_driver && else_driver->kind == OperationKind::Ite &&
        else_driver->operands.size() == 3 &&
        identicalOperand(op.operands[0], else_driver->operands[0])) {
        if (identicalOperand(op.operands[2], else_driver->operands[2])) return false;
        op.operands[2] = else_driver->operands[2];
        op.debug.reason = "folded same-guard mux chain through false branch";
        return true;
    }

    return false;
}

inline bool foldEquivalentStaticBitOperation(Operation& op) {
    const ValueType type = op.type;
    if (type.isArray() || type.width <= 0) return false;
    Operand replacement;
    const char* reason = nullptr;
    if (op.kind == OperationKind::Slice && op.operands.size() == 1 &&
        op.lo == 0 && op.hi == type.width - 1 &&
        sameType(op.operands[0].type, type)) {
        replacement = op.operands[0];
        reason = "folded full-width static slice in assign chain";
    } else if (op.kind == OperationKind::BitSelect && op.operands.size() == 1 &&
               type.width == 1 && op.bit == 0 &&
               op.operands[0].type.width == 1 && !op.operands[0].type.isArray()) {
        replacement = op.operands[0];
        reason = "folded one-bit static selection in assign chain";
    } else if ((op.kind == OperationKind::ReduceOr ||
                op.kind == OperationKind::ReduceAnd ||
                op.kind == OperationKind::ReduceXor) &&
               op.operands.size() == 1 && type.width == 1 &&
               op.operands[0].type.width == 1 && !op.operands[0].type.isArray()) {
        // Every supported reduction is the identity function on a one-bit
        // input.  Fold it before aliases are collected so register-read
        // helpers lower back to their rdata port.
        replacement = op.operands[0];
        reason = "folded one-bit reduction in assign chain";
    } else if (op.kind == OperationKind::WriteSlice && op.operands.size() == 2 &&
               op.lo == 0 && op.hi == type.width - 1 &&
               sameType(op.operands[1].type, type)) {
        // A write covering the complete destination ignores its old value.
        replacement = op.operands[1];
        reason = "folded full-width static write in assign chain";
    } else if (op.kind == OperationKind::WriteBit && op.operands.size() == 2 &&
               type.width == 1 && op.bit == 0 &&
               op.operands[1].type.width == 1 && !op.operands[1].type.isArray()) {
        replacement = op.operands[1];
        reason = "folded one-bit static write in assign chain";
    } else {
        return false;
    }

    setAssign(op, std::move(replacement), type, reason);
    return true;
}

} // namespace assign_chain_detail

inline bool foldAssignChains(MutableProgram& graph) {
    MutableProgram::Aliases aliases;
    for (const auto& signal : graph.program().signals) {
        if (graph.isObservable(signal) || !signal.driver ||
            signal.driver->kind != OperationKind::Assign ||
            signal.driver->operands.size() != 1) {
            continue;
        }
        Operand replacement = signal.driver->operands.front();
        if (replacement.kind == OperandKind::Symbol && replacement.node == signal.id) continue;
        aliases[signal.id] = std::move(replacement);
    }

    bool changed = false;
    if (!aliases.empty()) changed = graph.replaceAliases(std::move(aliases)) || changed;

    for (const auto& signal : graph.program().signals) {
        changed |= graph.editDriver(signal.id, [&](Operation& op) {
            bool folded = assign_chain_detail::foldEquivalentStaticBitOperation(op);
            return assign_chain_detail::foldSameGuardMux(op, graph.program()) || folded;
        });
    }
    return changed;
}

} // namespace pred::beir::opt
