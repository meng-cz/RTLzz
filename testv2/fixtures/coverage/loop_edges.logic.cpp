#include <array>
#include <cstdint>

#pragma input_port code
uint8_t code;
#pragma input_port stop
bool stop;
#pragma output_port loop_trace
std::array<uint32_t, 11> loop_trace;

uint32_t classify(uint32_t bits, bool early) {
    for (int i = 0; i < 3; ++i) {
        if ((bits & (16u << i)) != 0u) continue;
        switch ((bits >> i) & 3u) {
        case 0: break;
        case 1:
            if (early) return 17u + i;
            break;
        case 2: return 33u + i;
        default:
            if (!early) return 49u + i;
            break;
        }
        if (early) break;
    }
    return 65u;
}

void hls_main() {
    uint32_t acc = code;
    for (int i = 3; i >= 0; --i) acc = acc * 3u + (code >> i);
    loop_trace[0] = acc;
    for (int i = 3; -2 <= i; i -= 2) acc = acc * 7u + i;
    loop_trace[1] = acc;
    for (int i = -3; i < 3; i += 2) {
        if (stop && i < 0) continue;
        acc = acc * 5u + i;
    }
    loop_trace[2] = acc;

    // Distinguish zero trips from one trip for the same initial condition.
    int k = -1;
    while (k > 0) {
        acc += 5u;
        --k;
    }
    loop_trace[3] = acc;
    do {
        acc += 13u;
        --k;
    } while (k > 0);
    loop_trace[4] = acc;
    for (int j = -1; j == -1; ++j) acc ^= 0x3333u;
    for (int j = 2; j != -2; --j) acc = acc * 5u + j;
    loop_trace[5] = acc;

    // Cross bit 63 in unsigned arithmetic without wrapping the counter.
    for (uint64_t n = 0x7ffffffffffffffeULL; n < 0x8000000000000002ULL; ++n)
        acc = acc * 3u + static_cast<uint32_t>(n >> 32);
    loop_trace[6] = acc;
    loop_trace[7] = classify(code, stop);

    for (int8_t i = -2; i <= 2; ++i) acc = acc * 7u + i;
    loop_trace[8] = acc;
    for (uint8_t i = 254; i != 2; ++i) acc = acc * 7u + i;
    loop_trace[9] = acc;
    for (int i = 0; i < 3; ++i) {
        for (int j = 2; j >= 0; --j) {
            if ((code & (1u << j)) != 0u) break;
            acc = acc * 7u + i + j;
        }
        if (stop && i == 1) break;
    }
    loop_trace[10] = acc;
}
