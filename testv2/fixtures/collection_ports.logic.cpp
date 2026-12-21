#include <array>
#include <cstdint>
#include <fixint.hpp>

// A list with two head ports and one tail port feeds two map write ports.
// Exercise the same array addressing, packing and template bounds as vulrtlgen.
#pragma input_port list_valid
std::array<bool, 3> list_valid;
#pragma input_port list_data
std::array<Int<9>, 3> list_data;
#pragma input_port take_tail
bool take_tail;
#pragma output_port list_pop
std::array<bool, 3> list_pop;
#pragma output_port map_write
std::array<bool, 2> map_write;
#pragma output_port map_key
std::array<Int<9>, 2> map_key;
#pragma output_port map_hash
std::array<Int<72>, 2> map_hash;

struct Key {
    uint8_t id;
    bool tag;
};

Key unpack(Int<9> data) {
    Key key = {};
    key.id = Int<8>(data.at<7, 0>()).to<uint8_t>();
    key.tag = ReduceOr(data.at<8, 8>());
    return key;
}

template<uint32_t P = 0> requires (P < 1)
Key pop_tail() {
    list_pop[P + 2] = true;
    return unpack(list_data[P + 2]);
}

template<uint32_t P = 0> requires (P < 2)
Key pop_head() {
    list_pop[P] = true;
    return unpack(list_data[P]);
}

template<uint32_t P = 0> requires (P < 2)
void insert_key(Key key) {
    Int<9> packed = 0;
    packed.at<7, 0>() = Int<8>(key.id);
    packed.at<8, 8>() = Int<1>(key.tag);
    map_key[P] = packed;
    map_hash[P] = Int<72>(key.id) << 64;
    map_write[P] = true;
}

void hls_main() {
    for (int i = 0; i < 3; ++i) list_pop[i] = false;
    for (int i = 0; i < 2; ++i) {
        map_write[i] = false;
        map_key[i] = 0;
        map_hash[i] = 0;
    }
    if (take_tail) {
        if (list_valid[2]) insert_key<1>(pop_tail());
    } else if (list_valid[1]) {
        insert_key<1>(pop_head<1>());
    }
    if (list_valid[0]) insert_key(pop_head());
}
