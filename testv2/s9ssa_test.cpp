#include "s0ast/S0AST.h"
#include "s0clang18/s018bridge.hpp"
#include "s1apinorm/S1APINorm.h"
#include "s2validate/S2Validate.h"
#include "s3statementize/S3Statementize.h"
#include "s4cfg/S4CFG.h"
#include "s5unroll/S5Unroll.h"
#include "s6inline/S6Inline.h"
#include "s7flatten/S7Flatten.h"
#include "s8opnorm/S8Norm.h"
#include "s9ssa/S9SSA.h"

#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using namespace pred;
using namespace pred::v2;

[[noreturn]] static void failCheck(const char* expr, const char* file, int line) {
    std::cerr << file << ":" << line << ": CHECK failed: " << expr << "\n";
    std::exit(1);
}

#define CHECK(condition) \
    do { \
        if (!(condition)) failCheck(#condition, __FILE__, __LINE__); \
    } while (false)

static FunctionAST parseFixture(const std::string& file) {
    std::vector<std::string> clang_args = {
        "-I.",
        "-Ithird_party/vulsim/vullib",
        "-std=c++20",
    };
    pred::s0clang18::Clang18Options options;
    options.source_name = file;
    options.top_function = "hls_main";
    options.clang_args = clang_args;
    auto parsed = pred::s0clang18::buildS0ProgramWithClang18(options);
    if (!parsed.ok()) {
        std::cerr << (parsed.error ? parsed.error->message : "unknown error") << "\n";
    }
    CHECK(parsed.ok());
    CHECK(parsed.program.has_value());
    return pred::s0ast::surfaceAST(*parsed.program);
}

static s8opnorm::S8Type intType(int width) {
    return s8opnorm::S8Type{s8opnorm::S8TypeKind::Int, width};
}

static s8opnorm::S8Type boolType() {
    return s8opnorm::S8Type{s8opnorm::S8TypeKind::Bool, 1};
}

static s8opnorm::S8Literal literalBits(std::uint64_t value,
                                       s8opnorm::S8Type type,
                                       bool is_signed = false) {
    s8opnorm::S8Literal literal;
    literal.valid_width = type.width;
    literal.is_signed = is_signed;
    literal.source_text = std::to_string(value);
    literal.words.push_back(type.width >= 64 ? value : (value & ((std::uint64_t{1} << type.width) - 1)));
    return literal;
}

static s8opnorm::S8Operand var(s8opnorm::SymbolId symbol,
                               s8opnorm::S8Type type,
                               bool signed_view = false) {
    s8opnorm::S8Operand operand;
    operand.kind = s8opnorm::S8OperandKind::Var;
    operand.symbol = symbol;
    operand.type = type;
    operand.signed_view = signed_view;
    return operand;
}

static s8opnorm::S8Operand lit(std::uint64_t value,
                               s8opnorm::S8Type type,
                               bool signed_view = false) {
    s8opnorm::S8Operand operand;
    operand.kind = s8opnorm::S8OperandKind::Literal;
    operand.type = type;
    operand.signed_view = signed_view;
    operand.literal = literalBits(value, type, signed_view);
    return operand;
}

static s8opnorm::S8Symbol symbol(s8opnorm::SymbolId id,
                                 std::string name,
                                 s8opnorm::S8Type type,
                                 s8opnorm::S8SymbolRole role) {
    s8opnorm::S8Symbol out;
    out.id = id;
    out.debug_name = std::move(name);
    out.type = type;
    out.role = role;
    return out;
}

static s8opnorm::S8Stmt assign(s8opnorm::SymbolId target,
                               s8opnorm::S8Operand value) {
    s8opnorm::S8Stmt stmt;
    stmt.kind = s8opnorm::S8StmtKind::Assign;
    stmt.target = target;
    stmt.value = std::move(value);
    return stmt;
}

static s8opnorm::S8Stmt addOp(s8opnorm::SymbolId target,
                              s8opnorm::S8Operand lhs,
                              s8opnorm::S8Operand rhs,
                              int width) {
    s8opnorm::S8Stmt stmt;
    stmt.kind = s8opnorm::S8StmtKind::Op;
    stmt.target = target;
    stmt.op.kind = s8opnorm::S8OpKind::Add;
    stmt.op.result_width = width;
    stmt.op.operands = {std::move(lhs), std::move(rhs)};
    return stmt;
}

static s8opnorm::S8Terminator jump(int target) {
    s8opnorm::S8Terminator term;
    term.kind = s8opnorm::S8TermKind::Jump;
    term.jump_target = target;
    return term;
}

static s8opnorm::S8Terminator exitTerm() {
    s8opnorm::S8Terminator term;
    term.kind = s8opnorm::S8TermKind::Exit;
    return term;
}

static s8opnorm::S8Terminator branch(s8opnorm::S8Operand cond,
                                     int true_target,
                                     int false_target) {
    s8opnorm::S8Terminator term;
    term.kind = s8opnorm::S8TermKind::Branch;
    term.condition = std::move(cond);
    term.true_target = true_target;
    term.false_target = false_target;
    return term;
}

static s8opnorm::S8NormProgram baseProgram() {
    s8opnorm::S8NormProgram program;
    auto& fn = program.top;
    fn.name = "hls_main";
    fn.entry = 0;
    fn.exit = 0;
    fn.symbols.push_back(symbol(0, "a", intType(8), s8opnorm::S8SymbolRole::Port));
    fn.symbols.push_back(symbol(1, "cond", boolType(), s8opnorm::S8SymbolRole::Port));
    fn.symbols.push_back(symbol(2, "out", intType(8), s8opnorm::S8SymbolRole::Port));
    fn.symbols.push_back(symbol(3, "x", intType(8), s8opnorm::S8SymbolRole::Local));
    fn.ports.push_back(s8opnorm::S8Port{0, ParamDirection::Input, ParamPassingKind::Value});
    fn.ports.push_back(s8opnorm::S8Port{1, ParamDirection::Input, ParamPassingKind::Value});
    fn.ports.push_back(s8opnorm::S8Port{2, ParamDirection::Output, ParamPassingKind::MutableRef});
    s8opnorm::S8BasicBlock block;
    block.id = 0;
    block.terminator = exitTerm();
    fn.blocks.push_back(std::move(block));
    return program;
}

static std::string buildDebug(const s8opnorm::S8NormProgram& program) {
    s9ssa::SSAOptions options;
    options.debug_print = true;
    auto result = s9ssa::buildSSA(program, options);
    if (!result.ok()) std::cerr << result.error->formatted << "\n";
    CHECK(result.ok());
    CHECK(result.program.has_value());
    s9ssa::verifySSAProgram(result.program.value());
    CHECK(!result.debug_text.empty());
    return result.debug_text;
}

static std::string runSourceToS9(const std::string& file) {
    auto ast = parseFixture(file);
    auto s1 = s1apinorm::normalizeAPIs(ast);
    if (!s1.ok()) std::cerr << s1.error->formatted << "\n";
    CHECK(s1.ok());
    CHECK(s1.function.has_value());
    auto s2 = s2validate::validateFunctionAST(s1.function.value());
    if (!s2.ok()) std::cerr << s2.error->formatted << "\n";
    CHECK(s2.ok());
    auto s3 = s3statementize::statementizeFunctionAST(s1.function.value());
    if (!s3.ok()) std::cerr << s3.error->formatted << "\n";
    CHECK(s3.ok());
    CHECK(s3.program.has_value());
    auto s4 = s4cfg::buildCFGProgram(s3.program.value());
    if (!s4.ok()) std::cerr << s4.error->formatted << "\n";
    CHECK(s4.ok());
    CHECK(s4.program.has_value());
    auto s5 = s5unroll::unrollCFGProgram(s4.program.value());
    if (!s5.ok()) std::cerr << s5.error->formatted << "\n";
    CHECK(s5.ok());
    CHECK(s5.program.has_value());
    auto s6 = s6inline::inlineCFGProgram(s5.program.value());
    if (!s6.ok()) std::cerr << s6.error->formatted << "\n";
    CHECK(s6.ok());
    CHECK(s6.program.has_value());
    auto s7 = s7flatten::flattenProgram(s6.program.value());
    if (!s7.ok()) std::cerr << s7.error->formatted << "\n";
    CHECK(s7.ok());
    CHECK(s7.program.has_value());
    auto s8 = s8opnorm::normalizeOperations(s7.program.value());
    if (!s8.ok()) std::cerr << s8.error->formatted << "\n";
    CHECK(s8.ok());
    CHECK(s8.program.has_value());
    s9ssa::SSAOptions options;
    options.debug_print = true;
    auto s9 = s9ssa::buildSSA(s8.program.value(), options);
    if (!s9.ok()) std::cerr << s9.error->formatted << "\n";
    CHECK(s9.ok());
    CHECK(s9.program.has_value());
    s9ssa::verifySSAProgram(s9.program.value());
    return s9.debug_text;
}

static s9ssa::SSAResult sourceToS9Result(const std::string& file) {
    auto ast = parseFixture(file);
    auto s1 = s1apinorm::normalizeAPIs(ast);
    if (!s1.ok()) std::cerr << s1.error->formatted << "\n";
    CHECK(s1.ok());
    CHECK(s1.function.has_value());
    auto s2 = s2validate::validateFunctionAST(s1.function.value());
    if (!s2.ok()) std::cerr << s2.error->formatted << "\n";
    CHECK(s2.ok());
    auto s3 = s3statementize::statementizeFunctionAST(s1.function.value());
    if (!s3.ok()) std::cerr << s3.error->formatted << "\n";
    CHECK(s3.ok());
    CHECK(s3.program.has_value());
    auto s4 = s4cfg::buildCFGProgram(s3.program.value());
    if (!s4.ok()) std::cerr << s4.error->formatted << "\n";
    CHECK(s4.ok());
    CHECK(s4.program.has_value());
    auto s5 = s5unroll::unrollCFGProgram(s4.program.value());
    if (!s5.ok()) std::cerr << s5.error->formatted << "\n";
    CHECK(s5.ok());
    CHECK(s5.program.has_value());
    auto s6 = s6inline::inlineCFGProgram(s5.program.value());
    if (!s6.ok()) std::cerr << s6.error->formatted << "\n";
    CHECK(s6.ok());
    CHECK(s6.program.has_value());
    auto s7 = s7flatten::flattenProgram(s6.program.value());
    if (!s7.ok()) std::cerr << s7.error->formatted << "\n";
    CHECK(s7.ok());
    CHECK(s7.program.has_value());
    auto s8 = s8opnorm::normalizeOperations(s7.program.value());
    if (!s8.ok()) std::cerr << s8.error->formatted << "\n";
    CHECK(s8.ok());
    CHECK(s8.program.has_value());
    return s9ssa::buildSSA(s8.program.value());
}

static void expectSourceToS9Error(const std::string& file,
                                  const std::string& message,
                                  const std::string& note = {}) {
    auto result = sourceToS9Result(file);
    CHECK(!result.ok());
    CHECK(result.error.has_value());
    CHECK(result.error->message.find(message) != std::string::npos);
    if (!note.empty()) {
        CHECK(result.error->context.note.find(note) != std::string::npos);
    }
}

static void straightLineVersionsIncrement() {
    auto program = baseProgram();
    auto& fn = program.top;
    fn.blocks[0].stmts.push_back(assign(2, var(0, intType(8))));
    fn.blocks[0].stmts.push_back(addOp(2, var(2, intType(8)), lit(1, intType(8)), 8));

    auto debug = buildDebug(program);
    CHECK(debug.find("assign out_v1 = a_v0<u8>") != std::string::npos);
    CHECK(debug.find("op out_v2 = Add<8>(out_v1<u8>, 0x1<u8>)") != std::string::npos);
    CHECK(debug.find("out initial=out_v0 final=out_v2") != std::string::npos);
}

static s8opnorm::S8NormProgram branchProgram(bool else_writes, bool use_local_after_merge) {
    auto program = baseProgram();
    auto& fn = program.top;
    fn.exit = 3;
    fn.blocks.clear();
    fn.blocks.resize(4);
    for (int i = 0; i < 4; ++i) fn.blocks[static_cast<std::size_t>(i)].id = i;
    fn.blocks[0].terminator = branch(var(1, boolType()), 1, 2);
    fn.blocks[1].stmts.push_back(assign(use_local_after_merge ? 3 : 2, lit(1, intType(8))));
    fn.blocks[1].terminator = jump(3);
    if (else_writes) {
        fn.blocks[2].stmts.push_back(assign(use_local_after_merge ? 3 : 2, lit(2, intType(8))));
    }
    fn.blocks[2].terminator = jump(3);
    if (use_local_after_merge) {
        fn.blocks[3].stmts.push_back(assign(2, var(3, intType(8))));
    }
    fn.blocks[3].terminator = exitTerm();
    return program;
}

static void ifElseCreatesPhi() {
    auto debug = buildDebug(branchProgram(true, false));
    CHECK(debug.find("bb3") != std::string::npos);
    CHECK(debug.find("phi out_v3 = phi(") != std::string::npos);
    CHECK(debug.find("bb1:out_v2") != std::string::npos);
    CHECK(debug.find("bb2:out_v1") != std::string::npos);
    CHECK(debug.find("out initial=out_v0 final=out_v3") != std::string::npos);
}

static void oneBranchOutputWriteMergesWithInitialValue() {
    auto debug = buildDebug(branchProgram(false, false));
    CHECK(debug.find("phi out_v2 = phi(bb1:out_v1, bb2:out_v0)") != std::string::npos);
    CHECK(debug.find("out initial=out_v0 final=out_v2") != std::string::npos);
}

static void sharedSuccessorsAndUnreachablePredecessor() {
    auto program = baseProgram();
    auto& fn = program.top;
    fn.exit = 5;
    fn.blocks.resize(7);
    for (int i = 0; i < 7; ++i) fn.blocks[i].id = i;
    fn.blocks[0].stmts.push_back(assign(3, var(0, intType(8))));
    auto& term = fn.blocks[0].terminator;
    term.kind = s8opnorm::S8TermKind::Switch;
    term.switch_value = var(0, intType(8));
    term.switch_targets = {{lit(1, intType(8)), 1}, {lit(2, intType(8)), 1},
                           {lit(3, intType(8)), 2}};
    term.default_target = 3;
    for (int i : {1, 2, 3, 6}) fn.blocks[i].terminator = jump(4);
    fn.blocks[1].stmts.push_back(assign(3, lit(9, intType(8))));
    fn.blocks[4].terminator = jump(5);
    fn.blocks[5].stmts.push_back(assign(2, var(3, intType(8))));
    fn.blocks[5].terminator = exitTerm();
    const auto result = s9ssa::buildSSA(program);
    CHECK(result.ok());
    const auto& blocks = result.program->top.blocks;
    CHECK(!blocks[6].reachable);
    CHECK(blocks[4].phis.size() == 1);
    const auto& phi = blocks[4].phis.front();
    CHECK(phi.base_symbol == 3);
    CHECK(phi.incoming.size() == 3);
    for (int i = 0; i < 3; ++i) CHECK(phi.incoming[i].pred == i + 1);
    CHECK(phi.incoming[0].value == blocks[1].stmts.front().target);
    CHECK(phi.incoming[1].value == blocks[0].stmts.front().target);
    CHECK(phi.incoming[2].value == phi.incoming[1].value);
    CHECK(blocks[5].stmts.front().value.value == phi.result);
    CHECK(result.program->top.ports[2].final_value == blocks[5].stmts.front().target);
}

static void localMissingIncomingIsRejected() {
    auto program = branchProgram(false, true);
    auto result = s9ssa::buildSSA(program);
    CHECK(!result.ok());
    CHECK(result.error->message.find("Read before definition for symbol 'x'") !=
          std::string::npos);
    CHECK(result.error->message.find("Hardware values are not implicitly initialized") !=
          std::string::npos);
}

static void explicitReadBeforeDefinitionIsRejected() {
    auto program = baseProgram();
    auto& fn = program.top;
    fn.blocks[0].stmts.push_back(assign(2, var(3, intType(8))));

    auto result = s9ssa::buildSSA(program);
    CHECK(!result.ok());
    CHECK(result.error.has_value());
    CHECK(result.error->message.find("Read before definition for symbol 'x'") !=
          std::string::npos);
    CHECK(result.error->message.find("Hardware values are not implicitly initialized") !=
          std::string::npos);
}

static void lookupWriteLowersToElementMuxes() {
    s8opnorm::S8NormProgram program;
    auto& fn = program.top;
    fn.name = "hls_main";
    fn.entry = 0;
    fn.exit = 0;
    fn.symbols.push_back(symbol(0, "idx", intType(2), s8opnorm::S8SymbolRole::Port));
    fn.symbols.push_back(symbol(1, "arr0", intType(4), s8opnorm::S8SymbolRole::Port));
    fn.symbols.push_back(symbol(2, "arr1", intType(4), s8opnorm::S8SymbolRole::Port));
    fn.ports.push_back(s8opnorm::S8Port{0, ParamDirection::Input, ParamPassingKind::Value});
    fn.ports.push_back(s8opnorm::S8Port{1, ParamDirection::Output, ParamPassingKind::MutableRef});
    fn.ports.push_back(s8opnorm::S8Port{2, ParamDirection::Output, ParamPassingKind::MutableRef});

    s8opnorm::S8Stmt lookupwrite;
    lookupwrite.kind = s8opnorm::S8StmtKind::LookupWrite;
    lookupwrite.lookup_index = var(0, intType(2));
    lookupwrite.lookup_value = lit(7, intType(8));
    lookupwrite.lookup_elements = {var(1, intType(4)), var(2, intType(4))};
    lookupwrite.lookup_write_targets = {1, 2};

    s8opnorm::S8BasicBlock block;
    block.id = 0;
    block.stmts.push_back(std::move(lookupwrite));
    block.terminator = exitTerm();
    fn.blocks.push_back(std::move(block));

    auto debug = buildDebug(program);
    CHECK(debug.find(" = lookupwrite(") == std::string::npos);
    CHECK(debug.find("lowered_lookupwrite") != std::string::npos);
    CHECK(debug.find("Eq<1>(idx_v0<u2>, 0x0<u2>)") != std::string::npos);
    CHECK(debug.find("Eq<1>(idx_v0<u2>, 0x1<u2>)") != std::string::npos);
    CHECK(debug.find("Mux<4>(") != std::string::npos);
    CHECK(debug.find("Trunc<4>(0x7<u8>)") != std::string::npos);
}

static void constantLookupPreservesOtherElements() {
    using namespace s8opnorm;
    S8NormProgram program;
    auto& fn = program.top;
    fn.name = "constant_lookup";
    fn.entry = fn.exit = 0;
    for (int i = 0; i < 2; ++i) {
        fn.symbols.push_back(symbol(i, "arr" + std::to_string(i), intType(8), S8SymbolRole::Port));
        fn.ports.push_back(S8Port{i, ParamDirection::Output, ParamPassingKind::MutableRef});
    }
    fn.symbols.push_back(symbol(2, "product", intType(4), S8SymbolRole::Local));
    fn.symbols.push_back(symbol(3, "readback", intType(8), S8SymbolRole::Local));

    S8BasicBlock block;
    block.id = 0;
    block.terminator = exitTerm();
    S8Stmt mul;
    mul.kind = S8StmtKind::Op;
    mul.target = 2;
    mul.op.kind = S8OpKind::Mul;
    mul.op.result_width = 4;
    mul.op.operands = {lit(1, intType(2), true), lit(1, intType(2), true)};
    S8Stmt write;
    write.kind = S8StmtKind::LookupWrite;
    write.lookup_index = var(2, intType(4));
    write.lookup_value = lit(7, intType(8));
    write.lookup_elements = {var(0, intType(8)), var(1, intType(8))};
    write.lookup_write_targets = {0, 1};
    S8Stmt read;
    read.kind = S8StmtKind::Lookup;
    read.target = 3;
    read.lookup_index = write.lookup_index;
    read.lookup_elements = write.lookup_elements;
    block.stmts = {mul, write, read};
    fn.blocks.push_back(block);

    // Two initial values, the product, one write and a readback.
    s9ssa::SSAOptions options;
    options.max_values = 5;
    auto result = s9ssa::buildSSA(program, options);
    CHECK(result.ok());
    const auto& top = result.program->top;
    CHECK(top.ports[0].initial_value == top.ports[0].final_value);
    const auto& stmts = top.blocks[0].stmts;
    CHECK(stmts.size() == 3);
    CHECK(stmts[0].op.operands[0].signed_view);
    CHECK(stmts[1].kind == s9ssa::S9StmtKind::Assign);
    CHECK(stmts[1].target == top.ports[1].final_value);
    CHECK(stmts[2].kind == s9ssa::S9StmtKind::Assign);
    CHECK(stmts[2].value.value == stmts[1].target);

    // A negative factor must not be interpreted as an unsigned address.
    auto& ops = fn.blocks[0].stmts;
    ops[0].op.operands[0] = lit(3, intType(2), true);
    auto negative = s9ssa::buildSSA(program);
    CHECK(negative.ok() && negative.summaries[0].lowered_lookupwrites == 2);
    // A known address cannot discard a non-identity fallback.
    ops[1].lookup_index = lit(0, intType(4));
    ops[1].lookup_elements[1] = var(0, intType(8));
    auto nested = s9ssa::buildSSA(program);
    CHECK(nested.ok() && nested.summaries[0].lowered_lookupwrites == 2);
}

static void lookupWriteImplicitOldElementReadBeforeDefinitionIsRejected() {
    s8opnorm::S8NormProgram program;
    auto& fn = program.top;
    fn.name = "hls_main";
    fn.entry = 0;
    fn.exit = 0;
    fn.symbols.push_back(symbol(0, "idx", intType(2), s8opnorm::S8SymbolRole::Port));
    fn.symbols.push_back(symbol(1, "arr0", intType(4), s8opnorm::S8SymbolRole::Local));
    fn.symbols.push_back(symbol(2, "arr1", intType(4), s8opnorm::S8SymbolRole::Local));
    fn.symbols.push_back(symbol(3, "out", intType(4), s8opnorm::S8SymbolRole::Port));
    fn.ports.push_back(s8opnorm::S8Port{0, ParamDirection::Input, ParamPassingKind::Value});
    fn.ports.push_back(s8opnorm::S8Port{3, ParamDirection::Output, ParamPassingKind::MutableRef});

    s8opnorm::S8Stmt lookupwrite;
    lookupwrite.kind = s8opnorm::S8StmtKind::LookupWrite;
    lookupwrite.lookup_index = var(0, intType(2));
    lookupwrite.lookup_value = lit(7, intType(8));
    lookupwrite.lookup_elements = {var(1, intType(4)), var(2, intType(4))};
    lookupwrite.lookup_write_targets = {1, 2};

    s8opnorm::S8BasicBlock block;
    block.id = 0;
    block.stmts.push_back(std::move(lookupwrite));
    block.stmts.push_back(assign(3, var(1, intType(4))));
    block.terminator = exitTerm();
    fn.blocks.push_back(std::move(block));

    auto result = s9ssa::buildSSA(program);
    CHECK(!result.ok());
    CHECK(result.error.has_value());
    CHECK(result.error->message.find("Read before definition for symbol 'arr0'") !=
          std::string::npos);
    CHECK(result.error->context.note.find("lookupwrite old element") != std::string::npos);
}

static void sourceExplicitReadBeforeDefinitionIsRejectedAtS9() {
    expectSourceToS9Error(
        "testv2/unit_fixtures/s9ssa/uninitialized_explicit_read.logic.cpp",
        "Read before definition for symbol 'value'");
}

static void sourceDynamicWriteImplicitReadBeforeDefinitionIsRejectedAtS9() {
    expectSourceToS9Error(
        "testv2/unit_fixtures/s9ssa/uninitialized_dynamic_write.logic.cpp",
        "Read before definition for symbol 'arr__idx_0'",
        "lookupwrite old element");
}

static void sourcePipelineRunsThroughS9() {
    auto debug = runSourceToS9("testv2/unit_fixtures/s9ssa/source_ssa.logic.cpp");
    CHECK(debug.find("s9ssa") != std::string::npos);
    CHECK(debug.find("out initial=out_v0") != std::string::npos);
    CHECK(debug.find("lowered_lookupwrite") != std::string::npos);
    CHECK(debug.find(" = lookupwrite(") == std::string::npos);
}

int main() {
    straightLineVersionsIncrement();
    ifElseCreatesPhi();
    oneBranchOutputWriteMergesWithInitialValue();
    sharedSuccessorsAndUnreachablePredecessor();
    localMissingIncomingIsRejected();
    explicitReadBeforeDefinitionIsRejected();
    lookupWriteLowersToElementMuxes();
    constantLookupPreservesOtherElements();
    lookupWriteImplicitOldElementReadBeforeDefinitionIsRejected();
    sourceExplicitReadBeforeDefinitionIsRejectedAtS9();
    sourceDynamicWriteImplicitReadBeforeDefinitionIsRejectedAtS9();
    sourcePipelineRunsThroughS9();
    return 0;
}
