#include "backend/beopt_boolean.hpp"

#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <string>

using namespace pred::beir;
using namespace pred::beir::opt;

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; std::exit(1); } } while (0)

static Operand input(Program& program, const std::string& name) {
    Signal signal;
    signal.id = program.signals.size();
    signal.name = name;
    signal.type = {1, {}};
    program.signals.push_back(signal);
    Operand value;
    value.kind = OperandKind::Symbol;
    value.node = signal.id;
    value.text = name;
    value.type = signal.type;
    return value;
}

static Operand operation(Program& program, OperationKind kind, OpCode opcode,
                         std::vector<Operand> operands) {
    Operation operation;
    operation.kind = kind;
    operation.op = opcode;
    operation.type = {1, {}};
    operation.operands = std::move(operands);
    Signal signal;
    signal.id = program.signals.size();
    signal.name = "n" + std::to_string(signal.id);
    signal.type = operation.type;
    signal.driver = std::move(operation);
    program.signals.push_back(signal);
    Operand value;
    value.kind = OperandKind::Symbol;
    value.node = signal.id;
    value.text = signal.name;
    value.type = signal.type;
    return value;
}

static Operand logicalNot(Program& program, Operand value) {
    return operation(program, OperationKind::Unary, OpCode::LogicNot, {value});
}

static Operand binary(Program& program, OpCode opcode, Operand lhs, Operand rhs) {
    return operation(program, OperationKind::Binary, opcode, {lhs, rhs});
}

static Operand ite(Program& program, Operand condition, Operand when_true,
                   Operand when_false) {
    return operation(program, OperationKind::Ite, OpCode::None,
                     {condition, when_true, when_false});
}

static bool evaluate(const Program& program, NodeId root,
                     const std::map<std::string, bool>& inputs) {
    std::map<NodeId, bool> cache;
    std::function<bool(const Operand&)> operand;
    std::function<bool(NodeId)> node = [&](NodeId id) -> bool {
        if (auto found = cache.find(id); found != cache.end()) return found->second;
        const Signal& signal = program.signal(id);
        if (!signal.driver) return cache[id] = inputs.at(signal.name);
        const Operation& op = *signal.driver;
        auto get = [&](std::size_t index) { return operand(op.operands.at(index)); };
        bool value = false;
        if (op.kind == OperationKind::Assign) value = get(0);
        else if (op.kind == OperationKind::Ite) value = get(0) ? get(1) : get(2);
        else if (op.kind == OperationKind::Unary && op.op == OpCode::LogicNot)
            value = !get(0);
        else if (op.kind == OperationKind::Binary &&
                 (op.op == OpCode::BitAnd || op.op == OpCode::LogicAnd))
            value = get(0) && get(1);
        else if (op.kind == OperationKind::Binary &&
                 (op.op == OpCode::BitOr || op.op == OpCode::LogicOr))
            value = get(0) || get(1);
        else CHECK(false);
        return cache[id] = value;
    };
    operand = [&](const Operand& value) {
        return value.kind == OperandKind::Literal
            ? !value.constant.isZero() : node(value.node);
    };
    return node(root);
}

static bool reachableIte(const Program& program, NodeId root) {
    std::map<NodeId, bool> visited;
    std::function<bool(NodeId)> visit = [&](NodeId id) {
        if (visited[id]) return false;
        visited[id] = true;
        const Signal& signal = program.signal(id);
        if (!signal.driver) return false;
        if (signal.driver->kind == OperationKind::Ite) return true;
        for (const Operand& value : signal.driver->operands)
            if (value.kind == OperandKind::Symbol && visit(value.node)) return true;
        return false;
    };
    return visit(root);
}

// Boolean normalization runs DCE and compacts node IDs.
static NodeId outputId(const Program& program) {
    for (const auto& signal : program.signals)
        if (signal.name == program.outputs.at(0)) return signal.id;
    std::abort();
}

static void checkEquivalent(const Program& before, const Program& after,
                            int input_count) {
    for (int bits = 0; bits < (1 << input_count); ++bits) {
        std::map<std::string, bool> inputs;
        for (int index = 0; index < input_count; ++index)
            inputs[std::string(1, static_cast<char>('a' + index))] =
                ((bits >> index) & 1) != 0;
        CHECK(evaluate(before, outputId(before), inputs) == evaluate(after, outputId(after), inputs));
    }
}

static void runToFixedPoint(MutableProgram& graph) {
    for (int round = 0; round < 8 && normalizeBooleanControl(graph); ++round) {}
}

static void guardedPhi() {
    Program program;
    auto a = input(program, "a");
    auto b = input(program, "b");
    auto c = input(program, "c");
    auto guard = binary(program, OpCode::LogicAnd, a, logicalNot(program, b));
    auto root = ite(program, guard, c, b);
    program.outputs.push_back(root.text);
    Program before = program;
    MutableProgram graph(program);
    runToFixedPoint(graph);
    CHECK(!reachableIte(graph.program(), outputId(graph.program())));
    checkEquivalent(before, graph.program(), 3);
}

static void directShortCircuitPhi() {
    Program program;
    auto a = input(program, "a");
    auto b = input(program, "b");
    auto root = ite(program, logicalNot(program, a), a, b);
    program.outputs.push_back(root.text);
    Program before = program;
    MutableProgram graph(program);
    runToFixedPoint(graph);
    CHECK(!reachableIte(graph.program(), outputId(graph.program())));
    checkEquivalent(before, graph.program(), 2);
}

static void booleanLaws() {
    for (bool consensus_case : {false, true}) {
        Program program;
        auto a = input(program, "a");
        auto b = input(program, "b");
        auto left = binary(program, OpCode::BitAnd, a, b);
        Operand root = consensus_case
            ? binary(program, OpCode::BitOr, left,
                     binary(program, OpCode::BitAnd, a, logicalNot(program, b)))
            : binary(program, OpCode::BitOr, a, left);
        program.outputs.push_back(root.text);
        Program before = program;
        MutableProgram graph(program);
        runToFixedPoint(graph);
        checkEquivalent(before, graph.program(), 2);
        CHECK(graph.program().signal(outputId(graph.program())).driver->kind == OperationKind::Assign);
    }
}

static void priorityMuxTruthTable() {
    Program program;
    auto a = input(program, "a");
    auto b = input(program, "b");
    auto c = input(program, "c");
    auto root = ite(program, a, b, c);
    program.outputs.push_back(root.text);
    MutableProgram graph(program);
    runToFixedPoint(graph);
    CHECK(!reachableIte(graph.program(), outputId(graph.program())));
    checkEquivalent(program, graph.program(), 3);
}

static void repeatedImplicationQueries() {
    Program program;
    boolean_detail::Dag dag;
    auto x = input(program, "x"), y = input(program, "y"), z = input(program, "z");
    const auto a = dag.input(x), b = dag.input(y), c = dag.input(z);
    const auto both = dag.land(a, b);
    CHECK(!dag.implies(both, c));
    CHECK(!dag.implies(both, c));
    dag.relations()->imply(dag.relations()->input(x), dag.relations()->input(z));
    CHECK(dag.implies(both, c));
    CHECK(dag.implies(both, c));
    CHECK(!dag.implies(both, c ^ 1));
    CHECK(!dag.implies(c, both));
    CHECK(dag.land(both, c) == both);
    CHECK(dag.land(both, c ^ 1) == 0);
}

int main() {
    repeatedImplicationQueries();
    guardedPhi();
    directShortCircuitPhi();
    booleanLaws();
    priorityMuxTruthTable();
    std::cout << "beopt boolean tests passed\n";
}
