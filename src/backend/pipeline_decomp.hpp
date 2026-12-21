#pragma once

#include "backend/pipeline.hpp"
#include <functional>

namespace pred::pipeline::decomp {

using Score = std::function<Report(const beir::Program&)>;
void select(beir::Program& program, const std::vector<beir::NodeId>& eligible,
            const std::vector<double>& costs,
            const Score& score, Report& report);

} // namespace pred::pipeline::decomp
