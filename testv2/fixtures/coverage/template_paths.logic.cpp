#include <array>
#include <cstdint>
#include <fixint.hpp>

#pragma input_port data
Int<8> data;
#pragma input_port lane
Int<2> lane;
#pragma input_port invert
bool invert;
#pragma output_port encoded
std::array<Int<8>, 4> encoded;
#pragma output_port observed
std::array<Int<8>, 3> observed;
#pragma output_port folded
Int<8> folded;

enum class Mode : uint8_t { Direct, Reverse };
struct Entry {
    Int<8> value;
    bool live = true;
};
using Table = std::array<Entry, 4>;

template<unsigned N, bool Reverse = false> requires (N < 4)
Entry build_entry(Int<8> x) {
    static_assert(N < 4);
    Entry e{.value = x + Int<8>(N)};
    if constexpr (Reverse) e.value = ~e.value;
    return e;
}

void update(Entry& dst, const Entry& src, bool toggle) {
    Int<8> value = src.value;
    Int<8> mask = Repeat<8>(Int<1>(toggle));
    dst.value = value ^ mask;
    dst.live = !toggle;
}

Int<8> read_entry(const Entry& e) {
    return e.live ? e.value : Int<8>(0);
}

Int<8> read_entry(Int<8> raw) { return raw ^ Int<8>(0xa5); }

void hls_main() {
    Table table = {build_entry<0>(data), build_entry<1, true>(data),
                   build_entry<2>(data), build_entry<3, true>(data)};
    const Table snapshot = table;
    unsigned idx = lane.to<unsigned>();
    auto apply = [&]<unsigned N>(bool flip) {
        if constexpr (N == 0) update(table[0], snapshot[1], flip);
        else update(table[N], snapshot[N - 1], flip);
    };
    apply.template operator()<0>(invert);
    apply.template operator()<1>(!invert);
    apply.template operator()<2>(invert);
    apply.template operator()<3>(!invert);
    auto route = [&]<unsigned N>() -> void {
        if constexpr (N == 0) encoded[N] = table[N].value;
        else encoded[N] = read_entry(table[N]);
    };
    route.template operator()<0>();
    route.template operator()<1>();
    route.template operator()<2>();
    route.template operator()<3>();

    observed[0] = read_entry(snapshot[idx]);
    observed[1] = read_entry(table[idx]);
    observed[2] = read_entry(table[idx].value);
    auto mix = [&](Int<8> x) {
        auto low = [&](Int<8> y) { return Int<4>(y.at<3, 0>()); };
        return Cat(low(x), low(data));
    };
    Mode mode = invert ? Mode::Reverse : Mode::Direct;
    folded = mode == Mode::Direct ? mix(snapshot[idx].value) : mix(table[idx].value);
}
