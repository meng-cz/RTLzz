#pragma once

#include "backend/beir.hpp"
#include "backend/pipeline.hpp"
#include "backend/rtlgen.hpp"
#include "s9ssa/S9SSA.h"
#include "s10predicate/S10Predicate.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace pred::pipelinev2 {

enum class OutputKind {
    Beir,
    Rtl,
    PortMetadata,
};

enum class RtlDebugOutputKind {
    None,
    Structured,
    Text,
    TextAndStructured,
};

struct PipelineConfig {
    std::string source_name;
    std::optional<std::string> source_text;
    std::string top_function;
    std::vector<std::string> clang_args;
    int unroll_limit = 1024;
    std::optional<pipeline::Options> pipeline;
    // Zero means no artificial S7 leaf-symbol limit.
    std::size_t max_leaf_symbols = 0;
    std::vector<std::string> beopt_args;
    // Optional status hook. Called before each long-running frontend stage and
    // backend optimization iteration; stages remain silent when it is absent.
    std::function<void(const std::string&)> progress_callback;
    OutputKind output_kind = OutputKind::Rtl;
    RtlDebugOutputKind rtl_debug_output = RtlDebugOutputKind::None;
    // Use the external CIRCT HW/Comb/Seq bridge instead of the native SV emitter.
    // An unavailable or failed CIRCT invocation is a compilation error.
    bool use_circt = false;
    bool rtl_module_body = false;
    std::vector<std::pair<std::string, std::string>> rtl_port_bindings;
    // Allow each compilation to choose its own value limits. Default
    // construction retains the same limits as the standalone stages.
    s9ssa::SSAOptions ssa_options;
    s10predicate::PredicateOptions predicate_options;
};

struct PipelineResult {
    // Always the optimized combinational graph; sequential semantics are separate.
    std::optional<beir::Program> beir_program;
    std::optional<pipeline::Program> pipeline_program;
    std::optional<pipeline::Report> pipeline_report;
    std::string output_text;
    std::string rtl_debug_text;
    std::vector<rtlgen::RtlDebugSignal> rtl_debug_signals;
    std::string error_debug_text;
    std::string error_signal_debug_text;
    std::vector<rtlgen::RtlDebugSignal> error_rtl_debug_signals;
    std::vector<rtlgen::RtlDebugSignal> error_signal_debug_signals;
    std::string error;

    bool ok() const { return error.empty(); }
};

PipelineResult compile(const PipelineConfig& config);

} // namespace pred::pipelinev2
