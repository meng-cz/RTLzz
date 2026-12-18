#pragma once

#include "backend/beir.hpp"

namespace pred::beir::opt {

// Run after constant propagation; leave unsupported/out-of-range accesses alone.
// Static writes deliberately remain WriteSlice operations here.  Keeping their
// range metadata intact lets BitRangeUpdateCoalescing see and combine a whole
// update chain before it is lowered to slices and concatenation.
inline bool specializeConstantSlices(MutableProgram& graph) {
    auto& program = graph.program();
    bool changed = false;
    const auto count = program.signals.size();
    for (std::size_t id = 0; id < count; ++id) {
        changed |= graph.editDriver(id, [](Operation& op) {
            if (op.type.isArray() || op.operands.empty()) return false;
            const int base_width = op.operands[0].type.width;
            if (op.kind == OperationKind::DynamicSlice || op.kind == OperationKind::DynamicWriteSlice) {
                const bool write = op.kind == OperationKind::DynamicWriteSlice;
                if (op.operands.size() != (write ? 3u : 2u)) return false;
                const auto& index = op.operands[1];
                if (index.kind != OperandKind::Literal || !index.constant.fitsU64()) return false;
                const int width = write ? op.operands[2].type.width : op.type.width;
                if (width <= 0 || base_width < width ||
                    index.constant.toU64() > static_cast<std::uint64_t>(base_width - width)) return false;
                op.lo = static_cast<int>(index.constant.toU64());
                op.hi = op.lo + width - 1;
                op.kind = write ? OperationKind::WriteSlice : OperationKind::Slice;
                op.operands.erase(op.operands.begin() + 1);
            } else {
                return false;
            }
            op.debug.reason = "specialized constant-index slice access";
            return true;
        });
    }
    return changed;
}

} // namespace pred::beir::opt
