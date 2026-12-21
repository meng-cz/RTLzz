#include "backend/beir.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>

using namespace pred::beir;
#define CHECK(c) do { if (!(c)) { std::cerr << __LINE__ << ": " << #c << '\n'; std::exit(1); } } while (0)

static Operand literal(unsigned value) {
    Operand result;
    result.kind = OperandKind::Literal;
    result.type.width = result.constant.width = 8;
    result.constant.limbs = {value};
    return result;
}

static Operation assign(Operand value) {
    Operation op;
    setAssign(op, std::move(value), {8, {}}, "definition");
    return op;
}

static Operand define(Program& p, const std::string& name, Operation op) {
    Signal signal;
    signal.id = p.signals.size();
    signal.name = name;
    signal.type = op.type;
    addPrimaryDebugLoc(op.debug, {"dag.vul", int(signal.id + 1), 1});
    signal.debug = op.debug;
    signal.driver = std::move(op);
    p.signals.push_back(std::move(signal));
    return MutableProgram::symbolOperand(p.signals.back());
}

static void checkEdits() {
    Program p;
    auto x = define(p, "x", assign(literal(3)));
    define(p, "__beopt_width_3", assign(x)); // dead, collides with first temp
    Operation sum;
    sum.kind = OperationKind::Binary;
    sum.op = OpCode::Add;
    sum.type = x.type;
    sum.operands = {x, x};
    auto y = define(p, "out", sum);
    p.outputs = {"out"};
    p.ports.emplace_back().element_nodes = {y.node};
    p.captureSources();
    MutableProgram graph(std::move(p));
    const auto& program = graph.program();
    auto live = graph.liveNodes();
    CHECK(graph.useCounts()[x.node] == 3);
    CHECK(graph.useCounts(&live)[x.node] == 2);
    CHECK(graph.useCounts()[y.node] == 1);
    CHECK(graph.uses(x.node).size() == 3);
    CHECK(graph.uses(x.node)[2].operand == 1);
    graph.ensureValueFacts();
    CHECK(program.signal(y.node).value.value.toU64() == 6);
    const auto& order = graph.topologicalOrder();
    auto temp = graph.appendTemp(x.type, assign(x), "temp");
    CHECK(temp.text != "__beopt_width_3");
    CHECK(graph.uses(x.node).size() == 4);
    graph.replaceDriver(y.node, assign(temp), "redirected");
    CHECK(order.size() == 3); // pass-start snapshot until next query
    CHECK(graph.uses(x.node).size() == 2);
    CHECK(graph.uses(temp.node).front().consumer == y.node);
    CHECK(graph.topologicalOrder().back() == y.node);
    CHECK(program.signal(y.node).debug.primary_locs.front().line == 3);
    graph.ensureValueFacts();
    CHECK(program.signal(y.node).value.value.toU64() == 3);

    CHECK(graph.editWithTemps(y.node, [&](Operation& op) {
        // Force vector relocation while still using the original operation.
        auto capacity = program.signals.capacity();
        while (program.signals.size() <= capacity)
            temp = graph.appendTemp(x.type, assign(literal(7)), "grow");
        setAssign(op, temp, op.type, "after growth");
        return true;
    }));
    CHECK(program.findByName(temp.text)->id == temp.node);
    CHECK(graph.uses(temp.node).size() == 1);
    CHECK(graph.removeDeadNodes());
    CHECK(!graph.removeDeadNodes());
    CHECK(!program.findByName("x"));
    CHECK(program.findByName(temp.text)->id == 1);
    CHECK(program.ports.front().element_nodes.front() == 0);
    CHECK(program.signal(0).source_id == y.node);
    CHECK(program.signal(0).debug.derived_nodes == std::vector<NodeId>{1});
    CHECK(program.signal(0).driver->debug.reason == "after growth");
    CHECK(program.signal(0).debug.reason == "after growth");
    CHECK(graph.uses(1).front().consumer == 0);
    CHECK(graph.editDriver(1, [](Operation& op) {
        setAssign(op, literal(8), op.type, "changed literal");
        return true;
    }));
    graph.ensureValueFacts();
    CHECK(program.signal(0).value.value.toU64() == 8);
}

static void checkAliases() {
    Program p;
    auto a = define(p, "a", assign(literal(5)));
    auto b = define(p, "b", assign(a));
    auto sign = b;
    sign.signed_view = true;
    auto c = define(p, "c", assign(sign));
    auto y = define(p, "y", assign(c));
    auto z = define(p, "z", assign(b));
    p.outputs = {"y", "z"};
    p.captureSources();
    MutableProgram graph(std::move(p));
    const auto& program = graph.program();
    CHECK(graph.uses(a.node).size() == 1);
    CHECK(graph.replaceAliases({{c.node, sign}, {b.node, a}}));
    CHECK(graph.uses(a.node).size() == 4);
    CHECK(program.signal(y.node).driver->operands.front().signed_view);
    CHECK(!program.signal(z.node).driver->operands.front().signed_view);
    CHECK(graph.removeDeadNodes());
    CHECK(program.merged_sources.at(a.node).front() == b.node);
    CHECK(program.merged_sources.at(b.node).front() == c.node);
    CHECK(graph.replaceAliases({{a.node, literal(5)}}));
    CHECK(program.signal(1).driver->operands.front().constant.signed_view);
    CHECK(!program.signal(2).driver->operands.front().constant.signed_view);
}

int main() {
    checkEdits();
    checkAliases();
    Program p;
    auto a = define(p, "a", assign(literal(1)));
    auto b = define(p, "b", assign(a));
    MutableProgram graph(std::move(p));
    CHECK(graph.topologicalOrder().size() == 2);
    graph.replaceDriver(a.node, assign(b), "cycle");
    try {
        graph.topologicalOrder();
        CHECK(false);
    } catch (const std::runtime_error&) {}
}
