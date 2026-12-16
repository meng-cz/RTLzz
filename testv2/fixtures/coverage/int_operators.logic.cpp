#include <array>
#include <fixint.hpp>

#pragma input_port a
Int<4> a;
#pragma input_port b
Int<4> b;
#pragma input_port amount
Int<3> amount;

#pragma output_port arithmetic
std::array<Int<4>, 4> arithmetic;
#pragma output_port carry_sum
Int<5> carry_sum;
#pragma output_port products
std::array<Int<8>, 4> products;
#pragma output_port shifted
std::array<Int<4>, 3> shifted;
#pragma output_port relations
std::array<bool, 18> relations;
#pragma output_port bits
std::array<Int<4>, 4> bits;
#pragma output_port flags
std::array<bool, 6> flags;
#pragma output_port widened
std::array<Int<8>, 2> widened;
#pragma output_port narrow
std::array<Int<2>, 2> narrow;
#pragma output_port patched
Int<8> patched;
#pragma output_port selected
Int<4> selected;

void hls_main() {
    arithmetic[0] = a + b;
    arithmetic[1] = a - b;
    arithmetic[2] = -a;
    arithmetic[3] = a * b;
    carry_sum = AddCarry(a, b, amount.at<0>());
    products[0] = a * b;
    products[1] = a.sint() * b;
    products[2] = a * b.sint();
    products[3] = a.sint() * b.sint();

    // Amounts 4..7 must return zero, even for a negative arithmetic shift.
    shifted[0] = a << amount;
    shifted[1] = a >> amount;
    shifted[2] = a.sint() >> amount;
    bits[0] = a & b;
    bits[1] = a | b;
    bits[2] = a ^ b;
    bits[3] = ~a;
    widened[0] = Int<8>(a);
    widened[1] = Int<8>(a.sint());
    narrow[0] = Int<2>(a);
    narrow[1] = Int<2>(a.sint());

    relations[0] = a == b;
    relations[1] = a != b;
    relations[2] = a < b;
    relations[3] = a <= b;
    relations[4] = a > b;
    relations[5] = a >= b;
    relations[6] = a.sint() < b.sint();
    relations[7] = a.sint() <= b.sint();
    relations[8] = a.sint() > b.sint();
    relations[9] = a.sint() >= b.sint();
    relations[10] = a.sint() < b;
    relations[11] = a.sint() <= b;
    relations[12] = a.sint() > b;
    relations[13] = a.sint() >= b;
    relations[14] = a < b.sint();
    relations[15] = a <= b.sint();
    relations[16] = a > b.sint();
    relations[17] = a >= b.sint();

    flags[0] = ReduceAnd(a);
    flags[1] = ReduceOr(a);
    flags[2] = ReduceXor(a);
    flags[3] = !ReduceOr(b);
    flags[4] = ReduceAnd(a) && ReduceXor(b);
    flags[5] = ReduceOr(a) || ReduceAnd(b);

    Int<8> word = Cat(a, b);
    auto offset = amount.to<unsigned>();
    Int<1> previous = word.pick(offset);
    word.at<6, 4>() = amount;
    word.at<2>() = previous;
    word.pick<2>(offset & 3u) = b.at<3, 2>();
    word.pick(offset) = a.at<0>();
    patched = word;
    selected = Cat(previous, word.pick<2>(offset & 3u), word.at<2>());
}
