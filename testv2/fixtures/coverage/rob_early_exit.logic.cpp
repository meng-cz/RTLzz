#include <array>
#include <cstdint>

// The flattened ports group conditions by field, while each iteration
// consumes one slot from all fields. Preserve priority across wraparound.
#pragma input_port issued
std::array<bool, 16> issued;
#pragma input_port done
std::array<bool, 16> done;
#pragma input_port muldiv
std::array<bool, 16> muldiv;
#pragma input_port head
uint8_t head;
#pragma input_port count
uint8_t count;
#pragma output_port busy
bool busy;
#pragma output_port first
uint8_t first;

void hls_main() {
    busy = false;
    first = 16;
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned age = (i - head) & 15u;
        if (age < count && issued[i] && !done[i] && muldiv[i]) {
            busy = true;
            first = i;
            break;
        }
    }
}
