#include <array>
#include <cstdint>

#pragma input_port x
uint32_t x;
#pragma input_port y
uint32_t y;
#pragma output_port quotients
std::array<uint32_t, 5> quotients;
#pragma output_port remainders
std::array<uint32_t, 5> remainders;
#pragma output_port updates
std::array<uint32_t, 10> updates;
#pragma output_port increments
std::array<uint32_t, 8> increments;
#pragma output_port casts
std::array<uint32_t, 3> casts;

void hls_main() {
    // Identity, shift/mask, multiply-high, correction and high-bit divisors.
    quotients[0] = x / 1u;
    quotients[1] = x / 16u;
    quotients[2] = x / 3u;
    quotients[3] = x / 7u;
    quotients[4] = x / 0x80000001u;
    remainders[0] = x % 1u;
    remainders[1] = x % 16u;
    remainders[2] = x % 3u;
    remainders[3] = x % 7u;
    remainders[4] = x % 0x80000001u;

    // Keep every intermediate observable, including unsigned wraparound.
    uint32_t t = x;
    t += y;
    updates[0] = t;
    t *= 17u;
    updates[1] = t;
    t -= y;
    updates[2] = t;
    t ^= y;
    updates[3] = t;
    t &= 0xff00ff00u;
    updates[4] = t;
    t |= y;
    updates[5] = t;
    t <<= (y & 31u);
    updates[6] = t;
    t >>= (x & 31u);
    updates[7] = t;
    t /= 5u;
    updates[8] = t;
    t %= 13u;
    updates[9] = t;

    uint32_t n = x;
    increments[0] = n++;
    increments[1] = n;
    increments[2] = ++n;
    increments[3] = n;
    increments[4] = n--;
    increments[5] = n;
    increments[6] = --n;
    increments[7] = n;

    casts[0] = static_cast<uint8_t>(x);
    casts[1] = static_cast<uint32_t>(static_cast<int8_t>(x));
    casts[2] = static_cast<uint16_t>(x) + static_cast<uint16_t>(y);
}
