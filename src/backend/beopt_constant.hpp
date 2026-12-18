#pragma once

#include "backend/beir.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace pred::beir::opt {
namespace constant_detail {

inline int widthOf(const ValueType& type) {
    return type.width > 0 ? type.width : 1;
}

inline std::size_t limbCount(int width) {
    return width <= 0 ? 0 : static_cast<std::size_t>((width + 63) / 64);
}

inline std::uint64_t highMask(int width) {
    int rem = width % 64;
    if (rem == 0) return std::numeric_limits<std::uint64_t>::max();
    return (std::uint64_t{1} << rem) - 1;
}

inline void trim(std::vector<std::uint64_t>& limbs, int width) {
    limbs.resize(limbCount(width), 0);
    if (!limbs.empty()) limbs.back() &= highMask(width);
}

inline bool sameConstant(std::vector<std::uint64_t> lhs,
                         std::vector<std::uint64_t> rhs,
                         int width) {
    trim(lhs, width);
    trim(rhs, width);
    return lhs == rhs;
}

inline Operand literalOperandFromFacts(const ValueFacts& facts,
                                       const ValueType& type,
                                       bool signed_view = false) {
    Operand operand;
    operand.kind = OperandKind::Literal;
    operand.type = type;
    operand.signed_view = signed_view || facts.value.signed_view;
    operand.constant = facts.value;
    operand.constant.width = widthOf(type);
    operand.constant.signed_view = operand.signed_view;
    trim(operand.constant.limbs, operand.constant.width);
    operand.text = "const";
    return operand;
}

inline bool canFoldResult(OperationKind kind) {
    return kind != OperationKind::PortRead &&
           kind != OperationKind::Lookup &&
           kind != OperationKind::ArrayAccess &&
           kind != OperationKind::Aggregate &&
           kind != OperationKind::Call;
}

inline bool propagateConstantOperands(Operation& op, const Program& program) {
    bool changed = false;
    for (Operand& operand : op.operands) {
        if (operand.kind != OperandKind::Symbol) continue;
        const Signal* source = program.findSignal(operand.node);
        if (!source || !source->value.valid || !source->value.constant) continue;
        operand = literalOperandFromFacts(source->value, operand.type, operand.signed_view);
        changed = true;
    }
    if (changed) op.debug.reason = "propagated constant operands";
    return changed;
}

inline bool foldConstantResult(Operation& op, const ValueFacts& facts) {
    if (!facts.valid || !facts.constant || !canFoldResult(op.kind)) return false;

    const int width = widthOf(op.type);
    if (op.kind == OperationKind::Assign && op.operands.size() == 1 &&
        op.operands[0].kind == OperandKind::Literal &&
        op.operands[0].constant.signed_view == facts.value.signed_view &&
        sameConstant(op.operands[0].constant.limbs, facts.value.limbs, width)) {
        return false;
    }

    setAssign(op,
              literalOperandFromFacts(facts, op.type),
              op.type,
              "constant folded by BEIR constant propagation");
    return true;
}

} // namespace constant_detail

inline bool foldConstants(MutableProgram& graph) {
    using namespace constant_detail;

    graph.ensureValueFacts();
    bool changed = false;
    for (NodeId id : graph.topologicalOrder()) {
        changed |= graph.editDriver(id, [&](Operation& op) {
            bool propagated = propagateConstantOperands(op, graph.program());
            return foldConstantResult(op, graph.program().signal(id).value) || propagated;
        });
    }
    return changed;
}

} // namespace pred::beir::opt
