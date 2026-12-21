#include <fixint.hpp>

#pragma input_port left
Int<65> left;
#pragma input_port right
Int<65> right;
#pragma input_port shift_amount
Int<8> shift_amount;
#pragma input_port carry
bool carry;

#pragma output_port sum
Int<66> sum;
#pragma output_port difference
Int<65> difference;
#pragma output_port ordered
bool ordered;
#pragma output_port sign_extended
Int<129> sign_extended;
#pragma output_port shifted_left
Int<65> shifted_left;
#pragma output_port shifted_right
Int<65> shifted_right;
#pragma output_port shifted_signed
Int<65> shifted_signed;
#pragma output_port at_width
Int<65> at_width;
#pragma output_port at_last_bit
Int<65> at_last_bit;
#pragma output_port window
Int<17> window;
#pragma output_port patched_word
Int<130> patched_word;
#pragma output_port folded_bits
Int<3> folded_bits;

void hls_main() {
    sum = AddCarry(left, right, carry);
    difference = left - right;
    ordered = left.sint() <= right;
    sign_extended = Int<129>(left.sint());
    shifted_left = left << shift_amount;
    shifted_right = left >> shift_amount;
    shifted_signed = left.sint() >> shift_amount;
    at_width = left.sint() >> 65u;
    at_last_bit = left.sint() >> 64u;

    // Start offsets 49..64 straddle the first word boundary. A later write
    // overlaps both the dynamic window and the boundary between the two inputs.
    Int<130> pair = Cat(left, right);
    unsigned pos = 49u + (shift_amount.to<unsigned>() & 15u);
    window = pair.pick<17>(pos);
    pair.pick<17>(pos) = left.at<16, 0>();
    pair.at<68, 61>() = right.at<64, 57>();
    pair.pick(128u + (shift_amount.to<unsigned>() & 1u)) = Int<1>(carry);
    patched_word = pair;
    folded_bits = Cat(Int<1>(ReduceOr(pair)), Int<1>(ReduceAnd(pair)), Int<1>(ReduceXor(pair)));
}
