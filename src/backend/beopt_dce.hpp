#pragma once

#include "backend/beir.hpp"

namespace pred::beir::opt {

inline bool eliminateDeadNodes(MutableProgram& graph) {
    return graph.removeDeadNodes();
}

} // namespace pred::beir::opt
