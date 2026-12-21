#pragma once

#include "debug/DebugLoc.h"

#include <cstdint>
#include <optional>
#include <memory>
#include <utility>
#include <string>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace pred::beir {

using NodeId = std::uint64_t;
constexpr NodeId kInvalidNodeId = UINT64_MAX;

enum class OperandKind {
    Symbol,
    Literal,
    Port,
};

enum class OperationKind {
    Assign,
    PortRead,
    AddCarry,
    Binary,
    Unary,
    ArrayAccess,
    Call,
    Cast,
    Ite,
    // Ordered multi-way selection. Operands are
    // [condition0, value0, condition1, value1, ..., default_value].
    // The first true condition wins.
    Case,
    ZExt,
    SExt,
    Trunc,
    Slice,
    BitSelect,
    WriteSlice,
    WriteBit,
    Concat,
    Repeat,
    ReduceOr,
    ReduceAnd,
    ReduceXor,
    DynamicBitSelect,
    DynamicSlice,
    DynamicWriteSlice,
    DynamicWriteBit,
    Lookup,
    Aggregate,
};

enum class OpCode {
    None,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    BitAnd,
    BitOr,
    BitXor,
    LogicAnd,
    LogicOr,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Shl,
    Shr,
    LogicNot,
    BitNot,
    Neg,
};

enum class PortDirection {
    Input,
    Output,
    Unknown,
};

enum class DebugOrigin {
    Source,
    Generated,
};

struct DebugInfo {
    DebugOrigin origin = DebugOrigin::Generated;
    std::optional<DebugLoc> decl_loc;
    std::vector<DebugLoc> primary_locs;
    std::vector<DebugLoc> related_locs;
    std::vector<std::string> messages;
    // Legacy flattened view kept during the staged migration.  New code should
    // write decl_loc/primary_locs/related_locs and let helpers maintain this.
    std::vector<DebugLoc> source_locs;
    // Legacy single message kept for old BEIR text consumers.
    std::string reason;
    std::vector<NodeId> derived_nodes;
    std::vector<std::string> derived_names;

    bool hasSourceLoc() const;
};

struct ValueType {
    int width = 0;
    std::vector<int> array_dims;

    bool isArray() const { return !array_dims.empty(); }
};

struct Operand {
    OperandKind kind = OperandKind::Symbol;
    NodeId node = kInvalidNodeId;
    std::string text;
    struct Constant {
        std::vector<std::uint64_t> limbs;
        int width = 0;
        bool signed_view = false;

        bool isZero() const;
        bool isOne() const;
        bool isAllOnes() const;
        bool isBoolTrue() const;
        bool isBoolFalse() const;
        bool fitsU64() const;
        std::uint64_t toU64() const;
    } constant;
    ValueType type;
    bool signed_view = false;
};

struct ValueFacts {
    bool valid = false;
    int width = 0;
    bool constant = false;
    Operand::Constant value;
    std::vector<std::uint64_t> known_zero;
    std::vector<std::uint64_t> known_one;
};

struct Operation {
    OperationKind kind = OperationKind::Assign;
    OpCode op = OpCode::None;
    std::vector<Operand> operands;
    ValueType type;
    bool signed_truncation = false;
    int to_width = 0;
    int hi = -1;
    int lo = -1;
    int bit = -1;
    int times = 0;
    std::vector<DebugLoc> source_locs;
    DebugInfo debug;
};

inline bool hasValidCaseShape(const Operation& op) {
    return op.kind == OperationKind::Case && op.operands.size() >= 3 &&
           (op.operands.size() % 2) == 1;
}

inline std::size_t caseBranchCount(const Operation& op) {
    return hasValidCaseShape(op) ? (op.operands.size() - 1) / 2 : 0;
}

struct Signal {
    NodeId id = kInvalidNodeId;
    std::string name;
    ValueType type;
    std::string port_name;
    int port_element_index = -1;
    DebugInfo debug;
    ValueFacts value;
    std::optional<Operation> driver;
    // Stable across DCE compaction and driver replacement. Never a live NodeId.
    NodeId source_id = kInvalidNodeId;
};

struct Port {
    std::string name;
    PortDirection direction = PortDirection::Unknown;
    ValueType type;
    std::vector<NodeId> element_nodes;
};

struct SourceNode {
    std::vector<DebugLoc> locations;
    std::vector<NodeId> inputs;
};

struct Program {
    std::string function_name;
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
    std::vector<Port> ports;
    std::vector<Signal> signals;

    // Captured once before optimization, shared by pipeline scheduling trials.
    std::shared_ptr<const std::vector<SourceNode>> sources;
    std::unordered_map<NodeId, std::vector<NodeId>> merged_sources;
    void captureSources();
    Operand appendTemp(ValueType type, Operation driver, const std::string& reason);

    const Signal* findByName(const std::string& name) const;

    Signal* findSignal(NodeId id);
    const Signal* findSignal(NodeId id) const;
    Signal& signal(NodeId id);
    const Signal& signal(NodeId id) const;
    const Operation* driverOf(const Operand& value) const {
        if (value.kind != OperandKind::Symbol) return nullptr;
        const auto* s = findSignal(value.node);
        return s && s->driver ? &*s->driver : nullptr;
    }

private:
    friend class MutableProgram;
    // Indexed by ID so vector growth never invalidates a lookup.
    mutable std::size_t indexed_signals = 0;
    mutable std::unordered_map<std::string, NodeId> signal_names;
    std::uint64_t next_temp_name = 0;
};

void addDebugLoc(DebugInfo& debug, const DebugLoc& loc);
void addPrimaryDebugLoc(DebugInfo& debug, const DebugLoc& loc);
void addRelatedDebugLoc(DebugInfo& debug, const DebugLoc& loc);
void setDeclDebugLoc(DebugInfo& debug, const DebugLoc& loc);
void addDebugLocs(DebugInfo& debug, const std::vector<DebugLoc>& locs);
void addDebugInfoLocs(DebugInfo& debug, const DebugInfo& source);
void addDebugInfoAsRelated(DebugInfo& debug, const DebugInfo& source);
void addDebugMessage(DebugInfo& debug, const std::string& message);
void addDebugDerivedOperand(DebugInfo& debug, const Operand& operand);
void addDebugDerivedOperands(DebugInfo& debug, const std::vector<Operand>& operands);
void addOperandDebugLocs(DebugInfo& debug, const Program& program, const Operand& operand);
void addOperandDebugLocs(DebugInfo& debug, const Program& program, const std::vector<Operand>& operands);
void addOperandReplacementDebug(DebugInfo& debug,
                                const Program& program,
                                const Operand& before,
                                const Operand& after,
                                const std::string& message);
std::vector<DebugLoc> flattenedDebugLocs(const DebugInfo& debug);
std::vector<std::string> messageStack(const DebugInfo& debug);

inline bool sameType(const ValueType& lhs, const ValueType& rhs) {
    return lhs.width == rhs.width && lhs.array_dims == rhs.array_dims;
}

inline bool identicalConstant(const Operand::Constant& lhs, const Operand::Constant& rhs) {
    return lhs.width == rhs.width && lhs.signed_view == rhs.signed_view && lhs.limbs == rhs.limbs;
}

// Structural equality includes the use-site type and both signed views.
inline bool identicalOperand(const Operand& lhs, const Operand& rhs) {
    return lhs.kind == rhs.kind && lhs.node == rhs.node && lhs.text == rhs.text &&
           lhs.signed_view == rhs.signed_view && sameType(lhs.type, rhs.type) &&
           (lhs.kind != OperandKind::Literal || identicalConstant(lhs.constant, rhs.constant));
}

bool isCommutativeOp(OperationKind kind, OpCode op);
void hashCombine(std::uint64_t& seed, std::uint64_t value);

struct TypeSignature {
    int width = 0;
    std::vector<int> array_dims;

    bool operator==(const TypeSignature& other) const;
    bool operator<(const TypeSignature& other) const;
};

struct TypeSignatureHash {
    std::size_t operator()(const TypeSignature& sig) const;
};

struct ConstantSignature {
    int width = 0;
    bool signed_view = false;
    std::vector<std::uint64_t> limbs;

    bool operator==(const ConstantSignature& other) const;
    bool operator<(const ConstantSignature& other) const;
};

struct OperandSignature {
    OperandKind kind = OperandKind::Symbol;
    NodeId node = kInvalidNodeId;
    std::uint64_t text_id = 0;
    TypeSignature type;
    bool signed_view = false;
    ConstantSignature constant;

    bool operator==(const OperandSignature& other) const;
    bool operator<(const OperandSignature& other) const;
};

struct OperandSignatureHash {
    std::size_t operator()(const OperandSignature& sig) const;
};

struct OperationSignature {
    OperationKind kind = OperationKind::Assign;
    OpCode op = OpCode::None;
    TypeSignature type;
    bool signed_truncation = false;
    int to_width = 0;
    int hi = -1;
    int lo = -1;
    int bit = -1;
    int times = 0;
    std::vector<OperandSignature> operands;

    bool operator==(const OperationSignature& other) const;
};

struct OperationSignatureHash {
    std::size_t operator()(const OperationSignature& sig) const;
};

class MutableProgram {
public:
    explicit MutableProgram(Program program);

    const Program& program() const;
    Program finish();

    bool isObservable(const Signal& signal) const;
    bool isCseCandidate(const Operation& op) const;
    OperationSignature operationSignature(const Operation& op);
    using Aliases = std::unordered_map<NodeId, Operand>;
    bool replaceAliases(Aliases aliases);

    // Reverse edges are materialized only on demand. References expire on
    // mutation. Unlike useCounts(), these contain no synthetic output uses.
    struct Use { NodeId consumer; std::size_t operand; };
    const std::vector<Use>& uses(NodeId id);

    // Dense snapshots preserve edge multiplicity. A topological traversal
    // remains valid across edits until the next request for a fresh order.
    using NodeMask = std::vector<std::uint8_t>;
    const std::vector<NodeId>& topologicalOrder();
    NodeMask liveNodes() const;
    std::vector<unsigned> useCounts(const NodeMask* live = nullptr) const;
    bool removeDeadNodes();
    void ensureValueFacts();

    // A rewrite returns false only if it made no change. Non-growing edits
    // borrow the driver. Growing edits detach it so vector relocation is safe.
    template<class Rewrite>
    bool editDriver(NodeId id, Rewrite&& rewrite) {
        auto& driver = program_.signal(id).driver;
        if (!driver || !rewrite(*driver)) return false;
        driverChanged(id);
        return true;
    }
    template<class Rewrite>
    bool editWithTemps(NodeId id, Rewrite&& rewrite) {
        if (!program_.signal(id).driver) return false;
        Operation op = std::move(*program_.signal(id).driver);
        bool changed = rewrite(op);
        program_.signal(id).driver = std::move(op);
        if (changed) driverChanged(id);
        return changed;
    }
    void replaceDriver(NodeId id, Operation driver, const std::string& reason);
    Operand appendTemp(ValueType type, Operation driver, const std::string& reason);
    bool mergeDuplicates(const std::vector<std::pair<NodeId, NodeId>>& duplicates);
    static Operand symbolOperand(const Signal& signal);

private:
    Program program_;
    std::unordered_map<std::string, std::uint64_t> text_ids_;
    NodeMask observable_ids_;
    std::vector<NodeId> order_;
    std::optional<std::vector<std::vector<Use>>> users_;
    void indexOperands(const Signal& signal);
    bool order_dirty_ = true;
    std::uint64_t next_text_id_ = 1;
    bool value_facts_dirty_ = true;

    void rebuildObservableIds();
    void invalidate();
    void driverChanged(NodeId id, const Operation* previous = nullptr);
    void compact(const NodeMask& live, std::size_t count);
    std::uint64_t internText(const std::string& text);
    TypeSignature typeSignature(const ValueType& type) const;
    ConstantSignature constantSignature(const Operand::Constant& constant) const;
    OperandSignature operandSignature(const Operand& operand);
    void remapDebug(DebugInfo& debug, const std::vector<NodeId>& remap);
    void remapOperand(Operand& operand, const std::vector<NodeId>& remap);
    void analyzeValueFacts();
};

// Reset all operation-specific fields without dropping the definition's
// debug history. The owning graph synchronizes metadata on commit.
void resetOperationShape(Operation& op);
void refreshOperationDebug(Operation& op, const Program& program, const std::string& reason);
void setAssign(Operation& op, Operand value, const ValueType& type, const std::string& reason);
std::string emitText(const Program& program);

} // namespace pred::beir
