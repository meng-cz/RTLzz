#include <array>
#include <cstdint>

#pragma input_port control
uint8_t control;
#pragma input_port enable
bool enable;
#pragma output_port loops
std::array<uint32_t, 3> loops;
#pragma output_port dispatch
uint32_t dispatch;
#pragma output_port effects
std::array<uint32_t, 4> effects;
#pragma output_port decision
bool decision;
#pragma output_port result
uint32_t result;

bool mark(uint32_t& trace, uint32_t digit, bool value) {
    trace = trace * 8u + digit;
    return value;
}

uint32_t classify(uint32_t code, bool stop) {
    for (int i = 0; i < 3; ++i) {
        if ((code & (1u << i)) == 0u) continue;
        if (stop) return 17u + i;
        if (i == 1) break;
    }
    return 65u;
}

void hls_main() {
    uint32_t code = control;
    uint32_t acc = 0;
    int i = 0;
    while (i < 4) {
        ++i;
        if ((code & (1u << i)) == 0u) continue;
        acc = acc * 8u + i;
        if (enable && (code & 1u)) break;
    }
    loops[0] = acc;

    int j = 3;
    do {
        --j;
        if ((code & (16u << j)) != 0u) continue;
        acc = acc * 8u + j + 1u;
    } while (j > 0);
    loops[1] = acc;
    for (int k = 4; k != 0; --k) {
        if ((code & (1u << (k - 1))) != 0u) acc ^= 0x11u << (k - 1);
    }
    loops[2] = acc;

    // Shared labels, fallthrough, default and a shadowed local.
    uint32_t value = 3;
    switch (code & 7u) {
    case 0:
    case 1:
        value += 5u;
        // fall through
    case 2:
        value *= 9u;
        break;
    case 3: {
        uint32_t acc = 19;
        value = acc + code;
        break;
    }
    case 4:
    default:
    case 6:
        value = enable ? acc : code;
    }
    dispatch = value;

    // Each call appends a distinct digit, exposing skipped and duplicate calls.
    uint32_t trace = 0;
    decision = (enable && mark(trace, 1, (code & 1u) != 0u)) ||
               (mark(trace, 2, (code & 2u) != 0u) && mark(trace, 3, (code & 4u) != 0u));
    effects[0] = trace;
    bool choice = enable ? mark(trace, 4, (code & 8u) != 0u)
                         : mark(trace, 5, (code & 16u) != 0u);
    effects[1] = trace;
    effects[2] = choice ? code : ~code;
    effects[3] = classify(code, enable);
    if (!choice && (code & 128u)) {
        result = 1;
        return;
    }
    result = value ^ trace;
}
