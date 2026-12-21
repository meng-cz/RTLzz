#include <array>
#include <cstdint>

#pragma input_port x
uint8_t x;
#pragma output_port fields
std::array<uint32_t, 12> fields;

struct Slot { bool busy; };

enum class Kind : int8_t { Minus = -1, Zero = 0, Plus = 1 };

struct Record {
    uint32_t first = 11;
    uint32_t second = 13;
    Kind kind = Kind::Minus;
};

using Row = std::array<Record, 2>;

Row make_row(uint32_t data) {
    Record a{.second = data};
    Record b{data + 1u, data + 2u, Kind::Plus};
    return Row{a, b};
}

void hls_main() {
    const uint32_t i = x & 1u;
    const uint32_t j = (x >> 1) & 1u;
    uint32_t grid[2][2] = {{x}, {5u, 6u}};
    fields[0] = grid[i][j];
    grid[i][j] += 31u;
    fields[1] = grid[0][0] + 512u * grid[0][1];
    fields[2] = grid[1][0] + 512u * grid[1][1];

    Row row = make_row(x);
    Row saved = row;
    row[i].first = x + 17u;
    row[j].second ^= 7u;
    Record selected = i ? saved[0] : row[1];
    fields[3] = selected.first;
    fields[4] = selected.second;
    fields[5] = row[i].second;
    fields[6] = make_row(x + 3u)[j].first;
    fields[7] = static_cast<uint32_t>(static_cast<int32_t>(selected.kind));

    static const uint32_t lut[4] = {3u, 5u, 9u};
    fields[8] = lut[x & 3u];
    uint32_t value = 42;
    switch (selected.kind) {
    case Kind::Minus: value = 1; break;
    case Kind::Zero: value = 2; break;
    case Kind::Plus: break;
    }
    fields[9] = value;

    // A direct field read on a branch terminator must use the current
    // iteration's subscript, including iterations after the first one.
    std::array<Slot, 8> slots{};
    for (unsigned k = 0; k < 8; ++k) slots[k].busy = ((x >> k) & 1u) != 0;
    unsigned free_id = 8;
    unsigned occupied = 0;
    for (unsigned k = 0; k < 8; ++k) {
        if (slots[k].busy) occupied |= 1u << k;
        else free_id = k;
    }
    fields[10] = occupied;
    fields[11] = free_id;
}
