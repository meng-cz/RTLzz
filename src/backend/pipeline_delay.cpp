#include "backend/pipeline_delay.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rtlzz {
const char* pipelineOperationName(PipelineOperation operation) {
    static constexpr const char* names[] = {
        "Assign", "Add", "Subtract", "Multiply", "Divide", "Modulo", "AddCarry",
        "BitAnd", "BitOr", "BitXor", "LogicalAnd", "LogicalOr", "LogicalNot", "BitNot", "Negate",
        "Equal", "NotEqual", "Less", "LessEqual", "Greater", "GreaterEqual",
        "ShiftLeft", "ShiftRight", "Mux", "Case", "Lookup", "ArrayAccess", "Cast",
        "ZeroExtend", "SignExtend", "Truncate", "Slice", "BitSelect", "WriteSlice", "WriteBit",
        "Concat", "Repeat", "ReduceOr", "ReduceAnd", "ReduceXor",
        "DynamicBitSelect", "DynamicSlice", "DynamicWriteSlice", "DynamicWriteBit",
        "Aggregate", "Call",
    };
    constexpr auto count = sizeof(names) / sizeof(*names);
    static_assert(count == static_cast<std::size_t>(PipelineOperation::Call) + 1);
    auto index = static_cast<std::size_t>(operation);
    if (index >= count) throw std::runtime_error("pipeline: invalid operation");
    return names[index];
}
} // namespace rtlzz

namespace pred::pipeline {
namespace {
using namespace beir;
using Key = rtlzz::PipelineOperation;

Key key(const Operation& op) {
    if (op.kind == OperationKind::Binary || op.kind == OperationKind::Unary) switch (op.op) {
    case OpCode::Add: return Key::Add;
    case OpCode::Sub: return Key::Subtract;
    case OpCode::Mul: return Key::Multiply;
    case OpCode::Div: return Key::Divide;
    case OpCode::Mod: return Key::Modulo;
    case OpCode::BitAnd: return Key::BitAnd;
    case OpCode::BitOr: return Key::BitOr;
    case OpCode::BitXor: return Key::BitXor;
    case OpCode::LogicAnd: return Key::LogicalAnd;
    case OpCode::LogicOr: return Key::LogicalOr;
    case OpCode::Eq: return Key::Equal;
    case OpCode::Ne: return Key::NotEqual;
    case OpCode::Lt: return Key::Less;
    case OpCode::Le: return Key::LessEqual;
    case OpCode::Gt: return Key::Greater;
    case OpCode::Ge: return Key::GreaterEqual;
    case OpCode::Shl: return Key::ShiftLeft;
    case OpCode::Shr: return Key::ShiftRight;
    case OpCode::LogicNot: return Key::LogicalNot;
    case OpCode::BitNot: return Key::BitNot;
    case OpCode::Neg: return Key::Negate;
    case OpCode::None: break;
    }
    switch (op.kind) {
    case OperationKind::Assign: return Key::Assign;
    case OperationKind::AddCarry: return Key::AddCarry;
    case OperationKind::Ite: return Key::Mux;
    case OperationKind::Case: return Key::Case;
    case OperationKind::Lookup: return Key::Lookup;
    case OperationKind::ArrayAccess: return Key::ArrayAccess;
    case OperationKind::Cast: return Key::Cast;
    case OperationKind::ZExt: return Key::ZeroExtend;
    case OperationKind::SExt: return Key::SignExtend;
    case OperationKind::Trunc: return Key::Truncate;
    case OperationKind::Slice: return Key::Slice;
    case OperationKind::BitSelect: return Key::BitSelect;
    case OperationKind::WriteSlice: return Key::WriteSlice;
    case OperationKind::WriteBit: return Key::WriteBit;
    case OperationKind::Concat: return Key::Concat;
    case OperationKind::Repeat: return Key::Repeat;
    case OperationKind::ReduceOr: return Key::ReduceOr;
    case OperationKind::ReduceAnd: return Key::ReduceAnd;
    case OperationKind::ReduceXor: return Key::ReduceXor;
    case OperationKind::DynamicBitSelect: return Key::DynamicBitSelect;
    case OperationKind::DynamicSlice: return Key::DynamicSlice;
    case OperationKind::DynamicWriteSlice: return Key::DynamicWriteSlice;
    case OperationKind::DynamicWriteBit: return Key::DynamicWriteBit;
    case OperationKind::Aggregate: return Key::Aggregate;
    case OperationKind::Call: return Key::Call;
    default: throw std::runtime_error("pipeline: unsupported operation cost key");
    }
}

// Defaults for standalone rtlzz clients which do not supply XML rules.
rtlzz::PipelineDelay defaultRule(Key k, bool decomp) {
    rtlzz::PipelineDelay rule;
    if (!decomp) {
        rule.base = k == Key::Assign ? 0 : k == Key::Multiply ? 3 : 1;
        return rule;
    }
    switch (k) {
    case Key::Assign: case Key::Slice: case Key::BitSelect: case Key::Concat:
    case Key::ZeroExtend: case Key::SignExtend: case Key::Truncate: break;
    case Key::BitNot: rule.base = 0.125; break;
    case Key::Multiply: rule.minimum = 1; rule.per_root_product = 3.0 / 32; break;
    case Key::Add: case Key::Subtract: case Key::AddCarry:
        rule.minimum = 0.25; rule.per_bit = 1.0 / 64; break;
    default: rule.base = 1; break;
    }
    return rule;
}

unsigned levels(std::size_t count) {
    unsigned result = 0;
    for (auto n = count ? count - 1 : 0; n; n >>= 1) ++result;
    return result;
}

// Each parallel layer of 3:2 compressors leaves two rows per triple.
// The final two rows go to the carry-propagating adder.
unsigned compressorLevels(unsigned rows) {
    unsigned result = 0;
    while (rows > 2) {
        rows -= rows / 3;
        ++result;
    }
    return result;
}

double cost(const beir::Program& program, const Operation& op, Key k,
            const rtlzz::PipelineDelay& rule, std::size_t fanout) {
    const auto& args = op.operands;
    int width = op.type.width;
    std::size_t inputs = args.size();
    unsigned select = 0, compressors = 0;
    double product = 0;
    switch (k) {
    case Key::Multiply: {
        int a = std::min(width, multiplyOperand(program, args.at(0), width).type.width);
        int b = std::min(width, multiplyOperand(program, args.at(1), width).type.width);
        product = std::sqrt(double(a) * b);
        compressors = compressorLevels(std::min(a,b));
        break;
    }
    case Key::Equal: case Key::NotEqual: case Key::Less: case Key::LessEqual:
    case Key::Greater: case Key::GreaterEqual: case Key::LogicalAnd: case Key::LogicalOr:
    case Key::LogicalNot: case Key::ReduceAnd: case Key::ReduceOr: case Key::ReduceXor:
        // A one-bit result can depend on every bit of a wide input.
        for (const auto& arg : args) width = std::max(width, arg.type.width);
        break;
    case Key::Mux:
        inputs = 2;
        select = 1;
        break;
    case Key::Case:
        inputs = caseBranchCount(op) + 1;
        select = levels(inputs);
        break;
    case Key::Lookup: case Key::ArrayAccess:
        inputs = 1;
        for (int d : args.at(0).type.array_dims) {
            if (d <= 0 || inputs > SIZE_MAX / static_cast<unsigned>(d))
                throw std::runtime_error("pipeline: invalid lookup dimensions");
            inputs *= d;
        }
        if (args.at(1).kind != OperandKind::Literal) select = levels(inputs);
        break;
    case Key::ShiftLeft: case Key::ShiftRight:
    case Key::DynamicBitSelect: case Key::DynamicSlice:
    case Key::DynamicWriteSlice: case Key::DynamicWriteBit:
        width = args.at(0).type.width;
        if (args.at(1).kind != OperandKind::Literal)
            select = std::min(levels(width), static_cast<unsigned>(args[1].type.width));
        break;
    default: break;
    }
    const double logic = rule.base + rule.per_bit * width + rule.per_level * levels(width)
        + rule.per_input * (inputs ? inputs - 1 : 0) + rule.per_select_level * select
        + rule.per_root_product * product + rule.per_compressor_level * compressors;
    return std::max(rule.minimum, logic) + rule.per_fanout_level * levels(fanout);
}
} // namespace

void validateDelayModel(const rtlzz::PipelineDelayModel& model) {
    for (const auto& [operation, rule] : model) {
        const auto* name = rtlzz::pipelineOperationName(operation);
        for (auto value : {rule.base, rule.minimum, rule.per_bit, rule.per_level,
                           rule.per_input, rule.per_select_level, rule.per_root_product,
                           rule.per_compressor_level, rule.per_fanout_level})
            if (!std::isfinite(value) || value < 0)
                throw std::runtime_error(std::string("pipeline: invalid delay coefficient for ") + name);
    }
}

// Recover the digit widths hidden by frontend normalization for both
// intact and split multiplies. Never bypass an anchored port or turn a
// zero-extended sign bit into a negative value in a wider product.
Operand multiplyOperand(const beir::Program& program, const Operand& operand, int resultWidth) {
    auto value = operand;
    while (value.kind == OperandKind::Symbol) {
        const auto& signal = program.signal(value.node);
        if (!signal.port_name.empty() || !signal.driver || signal.driver->operands.size() != 1) break;
        const auto& ext = *signal.driver;
        const bool sign = ext.kind == OperationKind::SExt;
        if ((!sign && ext.kind != OperationKind::ZExt) || ext.operands[0].type.width >= value.type.width ||
            (sign && !value.signed_view && !value.constant.signed_view && resultWidth > value.type.width)) break;
        value = ext.operands[0];
        value.signed_view = sign;
        value.constant.signed_view = false;
    }
    return value;
}

double estimateDelay(const beir::Program& program, const Operation& op,
                     const Options& options, std::size_t fanout) {
    const auto k = key(op);
    if (auto it = options.operation_delay_weights.find(k); it != options.operation_delay_weights.end())
        return it->second;
    const auto it = options.delay_model.find(k);
    const auto rule = it == options.delay_model.end() ? defaultRule(k, options.decomp) : it->second;
    const double value = cost(program, op, k, rule, fanout);
    if (!std::isfinite(value))
        throw std::runtime_error(std::string("pipeline: delay overflow for ") + rtlzz::pipelineOperationName(k));
    return value;
}

} // namespace pred::pipeline
