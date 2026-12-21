#include "backend/pipeline_decomp.hpp"
#include "backend/pipeline_delay.hpp"
#include "backend/beopt_width.hpp"

#include <algorithm>
#include <tuple>

namespace pred::pipeline::decomp {
using namespace beir;
namespace width = beir::opt::width_detail;

namespace {
// Partition from low to high. A skewed cut gives the first/last carry
// segments unequal budgets when other operations share either stage.
struct Plan {
    int rows = 1, cols = 1, skew = 0;
    bool intact() const { return rows == 1 && cols == 1; }
};

std::vector<int> parts(int bits, int n, int skew = 0) {
    std::vector<int> sizes;
    int lo = 0;
    for (int i = 1; i <= n; ++i) {
        int end = int(std::int64_t(bits) * i / n);
        if (i < n) end += skew * (bits / (2*n));
        sizes.push_back(end - lo);
        lo = end;
    }
    return sizes;
}

bool signedView(const Operand& v) { return v.signed_view || v.constant.signed_view; }

struct Builder {
    beir::Program& p;
    const Operation& original;
    int bits;

    Operand emit(OperationKind kind, int n, std::vector<Operand> args, OpCode code = OpCode::None) {
        Operation op;
        op.kind = kind;
        op.op = code;
        op.operands = std::move(args);
        return p.appendTemp({n, {}}, std::move(op), "pipeline arithmetic decomposition");
    }

    Operand resize(Operand x, int n, bool sign) {
        const int old = x.type.width;
        x.signed_view = x.constant.signed_view = false;
        if (old == n) return x;
        const auto kind = old > n ? OperationKind::Trunc : sign ? OperationKind::SExt : OperationKind::ZExt;
        return width::appendResizeTemp(p, x, {n, {}}, kind, "pipeline arithmetic extension");
    }

    Operand slice(Operand x, int lo, int n) {
        x.signed_view = x.constant.signed_view = false;
        if (x.type.width == n) return x;
        return width::appendSliceTemp(p, x, lo, n, {n, {}}, "pipeline arithmetic slice");
    }

    // Only the top digit of a signed operand is signed. The product of
    // two digits fits in their combined width, even with mixed signs.
    std::vector<Operand> digits(const Operand& x, int count) {
        std::vector<Operand> result;
        int lo = 0;
        for (int n : parts(std::min(x.type.width, bits), count)) {
            auto v = slice(x, lo, n);
            lo += n;
            v.signed_view = lo == x.type.width && signedView(x);
            result.push_back(v);
        }
        return result;
    }

    Operand multiply(Plan plan) {
        const auto a = digits(original.operands[0], plan.rows);
        const auto b = digits(original.operands[1], plan.cols);
        std::vector<Operand> row;
        int base = 0;
        for (const auto& x : a) {
            int offset = base;
            for (const auto& y : b) {
                if (offset >= bits) break; // high terms vanish modulo 2^bits
                const int n = std::min(bits-offset, x.type.width + y.type.width);
                auto product = emit(OperationKind::Binary, n, {x, y}, OpCode::Mul);
                auto term = resize(product, bits-offset, signedView(x) || signedView(y));
                if (offset) term = emit(OperationKind::Concat, bits, {term, width::literal(0, offset)});
                row.push_back(term);
                offset += y.type.width;
            }
            base += x.type.width;
        }
        // Balanced pairwise reduction. An odd leaf can bypass a level.
        while (row.size() > 1) {
            std::vector<Operand> next;
            for (std::size_t i = 0; i < row.size(); i += 2)
                next.push_back(i+1 == row.size() ? row[i] :
                    emit(OperationKind::Binary, bits, {row[i], row[i+1]}, OpCode::Add));
            row = std::move(next);
        }
        return row.front();
    }

    Operand add(Plan plan) {
        const auto& args = original.operands;
        const bool adc = original.kind == OperationKind::AddCarry;
        const bool sub = original.op == OpCode::Sub;
        auto a = resize(args[0], bits, !adc && signedView(args[0]));
        auto b = resize(args[1], bits, !adc && signedView(args[1]));
        // a - b == a + ~b + 1 modulo the original result width.
        if (sub) b = emit(OperationKind::Unary, bits, {b}, OpCode::BitNot);
        auto carry = adc ? resize(args[2], 1, false) : width::literal(sub, 1);
        std::vector<Operand> sums;
        int lo = 0;
        for (int n : parts(bits, plan.rows, plan.skew)) {
            auto sum = emit(OperationKind::AddCarry, n+1, {slice(a,lo,n), slice(b,lo,n), carry});
            sums.push_back(slice(sum, 0, n));
            lo += n;
            if (lo < bits) carry = slice(sum, n, 1);
        }
        std::reverse(sums.begin(), sums.end());
        return emit(OperationKind::Concat, bits, std::move(sums));
    }
};

std::vector<Plan> variants(const Operation& op) {
    if (op.type.isArray()) return {};
    for (const auto& v : op.operands)
        if (v.type.isArray() || v.type.width < 1) return {};
    if (op.kind == OperationKind::Binary && op.op == OpCode::Mul) {
        const int a = std::min(op.operands[0].type.width, op.type.width);
        const int b = std::min(op.operands[1].type.width, op.type.width);
        if (std::max(a,b) < 48 || std::min(a,b) < 8) return {};
        std::vector<Plan> out;
        for (auto plan : {Plan{2,2}, Plan{3,3}, Plan{4,4}, Plan{2,1}, Plan{1,2},
                          Plan{2,3}, Plan{3,2}, Plan{2,4}, Plan{4,2}, Plan{1,4}, Plan{4,1}})
            if (a >= 8*plan.rows && b >= 8*plan.cols) out.push_back(plan);
        return out;
    }
    if (op.type.width >= 64 &&
        ((op.kind == OperationKind::Binary && (op.op == OpCode::Add || op.op == OpCode::Sub)) ||
         (op.kind == OperationKind::AddCarry && op.operands.size() == 3 && op.operands[2].type.width == 1)))
        return {{2}, {3}, {4}, {6}, {8}, {2,1,-1}, {2,1,1}, {3,1,-1}, {3,1,1}, {4,1,-1}, {4,1,1}};
    return {};
}

std::string rewrite(beir::Program& p, NodeId id, Plan plan) {
    // Copy the driver because appending temporaries may relocate signals.
    auto op = *p.signal(id).driver;
    Builder builder{p, op, op.type.width};
    const auto first = p.signals.size();
    const bool mul = op.op == OpCode::Mul;
    auto result = mul ? builder.multiply(plan) : builder.add(plan);
    std::string description = "node=" + std::to_string(id) + " ";
    if (mul) {
        description += "mul tiles=" + std::to_string(plan.rows) + "x" + std::to_string(plan.cols);
    } else {
        description += op.kind == OperationKind::AddCarry ? "adc" : op.op == OpCode::Sub ? "sub" : "add";
        description += " segments=";
        int i = 0;
        for (int n : parts(builder.bits, plan.rows, plan.skew))
            description += (i++ ? "+" : "") + std::to_string(n);
    }
    // Keep the observable node, debug identity, fan-out and port anchors.
    auto& signal = p.signal(id);
    for (auto i = first; i < p.signals.size(); ++i)
        p.signals[i].source_id = signal.source_id;
    setAssign(*signal.driver, result, signal.type, description);
    refreshOperationDebug(*signal.driver, p, description);
    signal.debug = signal.driver->debug;
    return description;
}
} // namespace

void select(beir::Program& program, const std::vector<NodeId>& eligible,
            const std::vector<double>& costs,
            const Score& score, Report& report) {
    struct Site { NodeId id; double delay; std::vector<Plan> choices; };
    std::vector<Site> sites;
    for (auto id : eligible) {
        auto& op = *program.signal(id).driver;
        if (op.kind == OperationKind::Binary && op.op == OpCode::Mul)
            for (auto& v : op.operands) v = multiplyOperand(program, v, op.type.width);
        auto choices = variants(op);
        if (!choices.empty()) sites.push_back({id, costs[id], std::move(choices)});
    }
    auto best = score(program);
    report.intact_delay = best.final_delay;
    if (sites.empty() || !best.final_delay) return;
    // Bound compile time for unrolled designs. Prioritize costly operators.
    std::stable_sort(sites.begin(), sites.end(), [](const Site& a, const Site& b) {
        return a.delay > b.delay;
    });
    if (sites.size() > 16) sites.resize(16);
    using Plans = std::vector<Plan>;
    Plans selected(sites.size());
    auto consider = [&](const Plans& plans) {
        auto candidate = program;
        for (std::size_t i = 0; i < plans.size(); ++i)
            if (!plans[i].intact()) rewrite(candidate, sites[i].id, plans[i]);
        const auto trial = score(candidate);
        if (trial.final_delay < report.intact_delay &&
            std::tie(trial.final_delay, trial.register_bits) < std::tie(best.final_delay, best.register_bits)) {
            selected = plans;
            best = trial;
        }
    };
    // Equal critical paths may need simultaneous changes before either
    // helps. Seed jointly, then refine each site against the whole DAG.
    if (sites.size() > 1) {
        for (unsigned j = 0; j < 3; ++j) {
            Plans plans;
            for (const auto& site : sites) plans.push_back(site.choices[j % site.choices.size()]);
            consider(plans);
        }
    }
    for (std::size_t i = 0; i < sites.size(); ++i) {
        auto plans = selected;
        plans[i] = {};
        if (!selected[i].intact()) consider(plans);
        for (auto plan : sites[i].choices) {
            plans[i] = plan;
            consider(plans);
        }
    }
    for (std::size_t i = 0; i < sites.size(); ++i)
        if (!selected[i].intact()) report.decompositions.push_back(rewrite(program, sites[i].id, selected[i]));
}
} // namespace pred::pipeline::decomp
