#pragma once

#include "backend/pipeline.hpp"

namespace pred::pipeline {

void validateDelayModel(const rtlzz::PipelineDelayModel& model);
beir::Operand multiplyOperand(const beir::Program& program, const beir::Operand& operand, int resultWidth);
double estimateDelay(const beir::Program& program, const beir::Operation& op,
                     const Options& options, std::size_t fanout);

} // namespace pred::pipeline
