#include <array>
#include <cstdint>

#pragma input_port x
uint8_t x;
#pragma output_port values
std::array<uint32_t, 14> values;

struct Pair {
    uint32_t lo;
    uint32_t hi;
};

void hls_main() {
    uint32_t v = x;
    Pair pair{v, v + 1u};
    auto frozen = [=]() { return v + pair.hi; };
    auto live = [&]() { return v + pair.hi; };
    v += 7u;
    pair.hi *= 3u;
    auto mixed = [=, &pair]<unsigned N>() { return v + pair.hi + N; };
    values[0] = frozen();
    values[1] = live();
    values[2] = mixed.template operator()<1>();
    ++v;
    pair.hi += x;
    values[3] = frozen();
    values[4] = live();
    values[5] = mixed.template operator()<3>();

    auto nested = [=]() {
        auto inner = [=]() { return v ^ pair.hi; };
        return inner();
    };
    ++v;
    values[6] = nested();
    auto forward = [&]() { return frozen() + live(); };
    values[7] = forward();

    {
        uint32_t v = 77;
        values[8] = live() + v;
    }
    auto count = [=]() mutable { return ++v; };
    values[9] = count();
    values[10] = count();
    values[11] = v;

    std::array<uint32_t, 2> a = {v, pair.hi};
    auto old = [=]() { return a[x & 1u]; };
    a[0] = 99;
    a[1] = 101;
    values[12] = old();
    uint32_t sum = 0;
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t local = x + i;
        auto snapshot = [=]() { return local; };
        local += 7u;
        sum = sum * 3u + snapshot();
    }
    values[13] = sum;
}
