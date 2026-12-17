#include <array>
#include <cstdint>

#pragma input_port x
uint8_t x;
#pragma output_port fields
std::array<uint32_t, 6> fields;

struct Slot {
    bool busy;
    uint32_t code;
};

uint32_t pick(uint32_t selected) {
    uint32_t values[5] = {0u, 11u, 22u, 33u, 44u};
    for (unsigned i = 1; i <= 4; ++i) {
        if (selected == i) return values[i];
    }
    return 99u;
}

void hls_main() {
    Slot slots[4]{};
    for (unsigned i = 0; i < 4; ++i) {
        slots[i].code = (x >> (2 * i)) & 3u;
        slots[i].busy = slots[i].code != 0;
    }

    // Pack each iteration separately so that a repeated first read is visible.
    uint32_t mask = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (slots[i].busy) mask |= 1u << i;
    }
    fields[0] = mask;

    uint32_t codes = 0;
    for (int i = 3; i >= 0; --i) {
        switch (slots[i].code) {
        case 0: codes |= 2u << (2 * i); break;
        case 1: codes |= 3u << (2 * i); break;
        case 2: break;
        default: codes |= 1u << (2 * i); break;
        }
    }
    fields[1] = codes;
    fields[2] = pick(x & 7u);

    bool grid[2][4]{};
    for (unsigned r = 0; r < 2; ++r) {
        for (unsigned c = 0; c < 4; ++c) {
            grid[r][c] = ((x >> (4 * r + c)) & 1u) != 0;
        }
    }
    uint32_t bits = 0;
    for (unsigned r = 0; r < 2; ++r) {
        for (unsigned c = 0; c < 4; ++c) {
            if (grid[r][c]) bits |= 1u << (4 * r + c);
        }
    }
    fields[3] = bits;

    // The loop variable lives inside the index operand of another read.
    uint32_t order[4] = {2u, 0u, 3u, 1u};
    uint32_t permuted = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (slots[order[i]].busy) permuted |= 1u << i;
    }
    fields[4] = permuted;

    // A runtime index must refer to the local symbol of its own iteration.
    uint32_t rotated = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned j = (i + x) & 3u;
        if (slots[j].busy) rotated |= 1u << i;
    }
    fields[5] = rotated;
}
