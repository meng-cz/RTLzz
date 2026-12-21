#include "pipelinev2/PipelineV2.h"

#include <iostream>
#include <string>

int main() {
    using namespace pred::pipelinev2;
    PipelineConfig config;
    config.source_name = "value_limits.logic.cpp";
    config.top_function = "hls_main";
    config.clang_args = {"-std=c++20", "-Ithird_party/vulsim/vullib"};
    config.source_text = R"cpp(
#pragma input_port enable
bool enable;
#pragma input_port data
unsigned int data;
#pragma output_port result
unsigned int result;
void hls_main() {
    if (enable) result = data;
    else result = 0;
}
)cpp";
    auto baseline = compile(config);
    if (!baseline.ok()) {
        std::cerr << baseline.error << "\n";
        return 1;
    }

    auto limited = config;
    limited.ssa_options.max_values = 1;
    auto s9 = compile(limited);
    if (s9.error.find("S9 value limit exceeded") == std::string::npos) return 2;

    // Lowering the branch needs a guard in addition to the SSA values.
    limited = config;
    limited.predicate_options.max_values = 1;
    auto s10 = compile(limited);
    if (s10.error.find("S10 value limit exceeded") == std::string::npos) return 3;

    auto relaxed = config;
    relaxed.ssa_options.max_values *= 2;
    relaxed.predicate_options.max_values *= 2;
    auto result = compile(relaxed);
    return result.ok() && result.output_text == baseline.output_text ? 0 : 4;
}
