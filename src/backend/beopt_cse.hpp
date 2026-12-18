#pragma once

#include "backend/beir.hpp"

#include <unordered_map>
#include <utility>

namespace pred::beir::opt {
inline bool mergeCommonExpressions(MutableProgram& graph) {
    const Program& program = graph.program();
    std::unordered_map<OperationSignature, NodeId, OperationSignatureHash> available;
    std::vector<std::pair<NodeId, NodeId>> duplicates;
    for (const auto& signal : program.signals) {
        if (graph.isObservable(signal) || !signal.driver || !graph.isCseCandidate(*signal.driver)) continue;
        auto [it, inserted] = available.emplace(graph.operationSignature(*signal.driver), signal.id);
        if (!inserted) duplicates.emplace_back(it->second, signal.id);
    }
    return graph.mergeDuplicates(duplicates);
}

} // namespace pred::beir::opt
