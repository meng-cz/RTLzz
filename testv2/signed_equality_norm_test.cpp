#include "s8opnorm/S8Norm.h"
#include <iostream>

using namespace pred;

int main() {
    s7flatten::S7FlattenedProgram program;
    auto& top = program.top;
    top.name = "signed_equality";
    top.entry = top.exit = 0;
    auto add_symbol = [&](const char* name, v2::TypeInfo type) {
        s7flatten::S7Symbol sym;
        sym.id = top.symbols.size();
        sym.debug_name = name;
        sym.type = type;
        sym.role = s7flatten::S7SymbolRole::Port;
        top.symbols.push_back(sym);
        s7flatten::S7Operand value;
        value.kind = s7flatten::S7OperandKind::Var;
        value.symbol = sym.id;
        value.type = type;
        return value;
    };
    auto value = add_symbol("phase", v2::make_hw_type("Int", 3, false));
    auto equal = add_symbol("equal", v2::canonical_bool_type());
    auto differs = add_symbol("differs", v2::canonical_bool_type());
    top.ports = {{value.symbol, v2::ParamDirection::Input, v2::ParamPassingKind::Value},
                 {equal.symbol, v2::ParamDirection::Output, v2::ParamPassingKind::MutableRef},
                 {differs.symbol, v2::ParamDirection::Output, v2::ParamPassingKind::MutableRef}};
    value.signed_view = true;
    s7flatten::S7Operand literal;
    literal.kind = s7flatten::S7OperandKind::Literal;
    literal.type = value.type;
    literal.literal_value = "4";
    literal.signed_view = true;

    s7flatten::S7BasicBlock block;
    block.id = 0;
    block.terminator.kind = s7flatten::S7TermKind::Exit;
    s7flatten::S7Stmt comparison;
    comparison.kind = s7flatten::S7StmtKind::Op;
    comparison.target = equal.symbol;
    comparison.op.kind = s7flatten::S7OpKind::Binary;
    comparison.op.binary_op = s7flatten::S7BinaryOp::Eq;
    comparison.op.operands = {value, literal};
    block.stmts.push_back(comparison);
    comparison.target = differs.symbol;
    comparison.op.binary_op = s7flatten::S7BinaryOp::Ne;
    comparison.op.operands[1].type = v2::make_hw_type("Int", 8, false);
    comparison.op.operands[1].literal_value = "252";
    comparison.op.operands[1].signed_view = false;
    block.stmts.push_back(comparison);
    top.blocks.push_back(block);

    const auto normalized = s8opnorm::normalizeOperations(program);
    if (!normalized.ok()) {
        std::cerr << normalized.error->formatted << '\n';
        return 1;
    }
    unsigned cmp_count = 0, sign_extensions = 0;
    for (const auto& bb : normalized.program->top.blocks) {
        for (const auto& stmt : bb.stmts) {
            if (stmt.kind != s8opnorm::S8StmtKind::Op) continue;
            const auto& op = stmt.op;
            if (op.kind == s8opnorm::S8OpKind::SExt && op.result_width == 8 &&
                op.operands[0].signed_view) ++sign_extensions;
            if (op.kind == s8opnorm::S8OpKind::Eq || op.kind == s8opnorm::S8OpKind::Ne) {
                const int width = op.kind == s8opnorm::S8OpKind::Eq ? 3 : 8;
                for (const auto& operand : op.operands) {
                    if (operand.signed_view || operand.type.width != width ||
                        (operand.kind == s8opnorm::S8OperandKind::Literal && operand.literal.is_signed)) return 2;
                }
                ++cmp_count;
            }
        }
    }
    if (cmp_count != 2 || sign_extensions != 1) return 3;
    std::cout << "SIGNED_EQUALITY_NORMALIZATION=PASS\n";
}
