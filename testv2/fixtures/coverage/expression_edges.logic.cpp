#include <array>
#include <cstdint>

#pragma input_port x
uint8_t x;
#pragma output_port result
std::array<uint32_t, 31> result;

uint32_t tag(int32_t x) { return x < 0 ? 11u : 12u; }
uint32_t tag(uint32_t x) { return x == 0 ? 21u : 22u; }

void assign_after_move(uint32_t& target, uint32_t& index) {
    ++index;
    target = 17u + index;
}

void hls_main() {
    uint32_t a[4] = {1u, 2u, 4u, 8u};
    uint32_t i = x & 1u;
    a[i++] += i;
    result[0] = i;
    result[1] = a[0] + 16u * a[1];
    a[++i] = i;
    result[2] = i;
    result[3] = a[2] + 16u * a[3];
    a[i] ^= i--;
    result[4] = i;
    result[5] = a[1] + 16u * a[2];
    assign_after_move(a[i], i);
    result[6] = a[1] + 32u * a[2] + 1024u * a[3];

    int8_t s = static_cast<int8_t>(x);
    int32_t wide = s;
    result[7] = tag(wide) + 100u * tag(static_cast<uint32_t>(wide));
    wide >>= x & 7u;
    result[8] = static_cast<uint32_t>(wide);
    result[9] = static_cast<uint32_t>(s + x);
    result[10] = (s < x ? 1u : 0u) | (s < 1u ? 2u : 0u) |
                 (static_cast<bool>(x) ? 4u : 0u);
    result[11] = static_cast<uint32_t>((s >> 2) * 3);

    int8_t small = s;
    small >>= 3;
    result[12] = small;
    small = s;
    // The shift count is valid for the promoted int, including counts 8..31.
    small >>= (x & 31u);
    result[13] = small;
    result[14] = static_cast<uint32_t>(s);
    result[15] = static_cast<uint32_t>(static_cast<int64_t>(s) < -1);

    // Builtin integer promotion, including nonzero constants with bit 0 clear.
    bool b = 2;
    result[16] = b;
    b = x;
    b <<= 1;
    result[17] = b;
    result[18] = static_cast<bool>(s);
    result[19] = static_cast<int32_t>(s) == -1;
    result[20] = s ? s : -1;
    result[21] = static_cast<int>(s) < x;
    result[22] = static_cast<unsigned>(s) < x;
    result[23] = +s;
    result[24] = -s;
    result[25] = ~s;
    result[26] = x > 127 ? s : x;
    result[27] = static_cast<uint64_t>(s) > 0xffffffffULL;
    result[28] = static_cast<uint16_t>(s);

    // A positive folded signed constant must keep its zero sign bit when
    // the optimizer narrows both operands before the final wide operation.
    result[29] = static_cast<uint32_t>(x) + 9 * 100;
    result[30] = static_cast<uint32_t>(x) - 9 * 100;
}
