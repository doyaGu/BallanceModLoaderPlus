#ifndef BML_BEHAVIOR_DETAIL_EDIT_PROGRAM_HPP
#define BML_BEHAVIOR_DETAIL_EDIT_PROGRAM_HPP

#include "BML/Behavior/Session.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace BML::Behavior {

namespace Detail {

struct EditStep {
    std::uint32_t Kind = 0;
    std::uint32_t Graph = BML_BEHAVIOR_EDIT_GRAPH;
    std::uint32_t Result = 0;
    std::uint32_t Flags = 0;
    std::uint32_t Target = 0;
    std::uint32_t Node = 0;
    std::uint32_t SlotKind = 0;
    // A link delay or a graph priority.
    std::int32_t Number = 0;
    std::string Name;
    std::optional<NodePattern> Pattern;
    std::shared_ptr<const CompiledBlock> Block;
    CKGUID Type{0, 0};
    Edit::Port Source;
    Edit::Port Sink;
    std::optional<Behavior::Value> Value;
    std::shared_ptr<HookHolder> Hook;
    std::vector<PatchOrder> Ordering;
    BML_ObjectRef Object{};
    CKGUID Operation{0, 0};
    CKGUID OperationResult{0, 0};
    CKGUID OperationInput1{0, 0};
    CKGUID OperationInput2{0, 0};
};

// The pools of one encoded edit program. Blocks and Hooks are copies of
// records whose storage the Edit keeps, so the Edit must outlive the call
// that receives Record().
struct EditWire {
    std::vector<BML_BehaviorEditStep> Steps;
    std::vector<BML_BehaviorPortRef> Ports;
    std::vector<BML_BehaviorValue> Values;
    std::vector<BML_BehaviorNodePattern> Patterns;
    std::vector<BML_BehaviorBlock> Blocks;
    std::vector<BML_BehaviorHookFunction> Hooks;
    std::vector<BML_BehaviorEditOrder> Orders;
    std::vector<BML_ObjectRef> Objects;
    std::vector<BML_BehaviorOperationSpec> Operations;

    [[nodiscard]] BML_BehaviorEditProgram Record() const noexcept {
        const auto pool = [](const auto &entries, auto &data,
                             std::uint32_t &count) {
            data = entries.empty() ? nullptr : entries.data();
            count = static_cast<std::uint32_t>(entries.size());
        };
        BML_BehaviorEditProgram program{};
        program.StructSize = sizeof(program);
        pool(Steps, program.Steps, program.StepCount);
        pool(Ports, program.Ports, program.PortCount);
        pool(Values, program.Values, program.ValueCount);
        pool(Patterns, program.Patterns, program.PatternCount);
        pool(Blocks, program.Blocks, program.BlockCount);
        pool(Hooks, program.Hooks, program.HookCount);
        pool(Orders, program.Orders, program.OrderCount);
        pool(Objects, program.Objects, program.ObjectCount);
        pool(Operations, program.Operations, program.OperationCount);
        return program;
    }
};

struct EditProgram {
    std::shared_ptr<SessionState> Session;
    int Code = BML_OK;
    Status Failure;
    std::uint32_t NextHandle = BML_BEHAVIOR_EDIT_GRAPH + 1u;
    std::vector<EditStep> Steps;
};

// These records only connect the public On(...) syntax to wire compilation.
// Their concrete shape is deliberately kept out of the domain headers.
struct PatchSymbols {
    std::shared_ptr<EditProgram> Edit;
    std::uint64_t Binding = 0;
    std::uint32_t HandleLimit = 0;
};

struct PatchTarget {
    std::shared_ptr<SessionState> Session;
    BML_ObjectRef Graph{};
    std::uint64_t Fingerprint = 0;
    std::shared_ptr<const BML::Behavior::Edit> Body;
    std::shared_ptr<EditProgram> Symbols;
    int Code = BML_OK;
    Status Failure;
};

struct PlanRule {
    std::uint32_t Targets = BML_BEHAVIOR_TARGETS_EACH;
    std::string Script;
    std::shared_ptr<const BML::Behavior::Edit> Body;
    std::shared_ptr<EditProgram> Symbols;
    int Code = BML_OK;
    Status Failure;
};

} // namespace Detail

inline Edit::Edit() : m_Program(std::make_shared<Detail::EditProgram>()) {}

inline Edit::Graph Edit::Root() const noexcept {
    return Graph{m_Program, BML_BEHAVIOR_EDIT_GRAPH};
}

inline Detail::EditStep &Edit::Define(
    Detail::EditProgram &program, std::uint32_t scope, std::uint32_t kind) {
    return Define(program, scope, kind, program.NextHandle++);
}

inline Detail::EditStep &Edit::Define(
    Detail::EditProgram &program, std::uint32_t scope, std::uint32_t kind,
    std::uint32_t result) {
    Detail::EditStep step;
    step.Kind = kind;
    step.Graph = scope;
    step.Result = result;
    program.Steps.push_back(std::move(step));
    return program.Steps.back();
}

inline Edit::Port Edit::Append(
    const std::shared_ptr<Detail::EditProgram> &program,
    std::uint32_t scope, Node owner, std::uint32_t slotKind,
    std::string_view name, CKGUID type) {
    if (!Require(*program, scope, owner, "Appended port owner"))
        return {};
    Detail::EditStep &step = Define(
        *program, scope, BML_BEHAVIOR_EDIT_APPEND_SLOT);
    step.Target = owner.m_Id;
    step.SlotKind = slotKind;
    step.Name.assign(name);
    step.Type = type;
    return Port{program, scope, step.Result, 0, CKGUID(0, 0), {}};
}

template <class Symbol>
inline bool Edit::Require(Detail::EditProgram &program, std::uint32_t scope,
                          const Symbol &symbol, std::string_view role) {
    const std::shared_ptr<Detail::EditProgram> owner = symbol.m_Edit.lock();
    if (owner.get() == &program && symbol.m_Id != 0 &&
        symbol.m_Scope == scope)
        return true;
    if (program.Code == BML_OK) {
        program.Code = BML_ERROR_INVALID_PARAMETER;
        program.Failure.Error = Behavior::Error::GraphLocalityInvalid;
        program.Failure.Phase = Behavior::Phase::Edit;
        program.Failure.Message = std::string(role) +
            " belongs to a different Behavior Edit.";
    }
    return false;
}

inline void Edit::RejectLiveView(
    Detail::EditProgram &program, std::string_view kind) {
    if (program.Code != BML_OK)
        return;
    program.Code = BML_ERROR_INVALID_PARAMETER;
    program.Failure.Error = Behavior::Error::GraphLocalityInvalid;
    program.Failure.Phase = Behavior::Phase::Edit;
    program.Failure.Message = "An empty Graph " + std::string(kind) +
        " cannot be used by a Behavior Edit.";
}

inline Edit::Graph Edit::EnterGraph(
    const std::shared_ptr<Detail::EditProgram> &program,
    std::uint32_t scope, const Node &node) {
    if (!Require(*program, scope, node, "Nested graph"))
        return {};
    // Every Graph() of one Node names the same scope, so their handles mix.
    for (const Detail::EditStep &entered : program->Steps) {
        if (entered.Kind == BML_BEHAVIOR_EDIT_ENTER_GRAPH &&
            entered.Graph == scope && entered.Target == node.m_Id)
            return Graph{program, entered.Result};
    }
    Detail::EditStep &step = Define(
        *program, scope, BML_BEHAVIOR_EDIT_ENTER_GRAPH);
    step.Target = node.m_Id;
    return Graph{program, step.Result};
}

inline std::shared_ptr<const Edit> Edit::Snapshot() const {
    if (!m_Program)
        throw std::logic_error("The Behavior Edit no longer exists.");
    auto copy = std::make_shared<Edit>();
    copy->m_Program->Session = m_Program->Session;
    copy->m_Program->Code = m_Program->Code;
    copy->m_Program->Failure = m_Program->Failure;
    copy->m_Program->NextHandle = m_Program->NextHandle;
    copy->m_Program->Steps = m_Program->Steps;
    return copy;
}

inline Edit::Graph Edit::Node::Graph() const {
    const std::shared_ptr<Detail::EditProgram> program = m_Edit.lock();
    if (!program)
        throw std::logic_error("The Behavior Edit no longer exists.");
    return Edit::EnterGraph(program, m_Scope, *this);
}

inline std::shared_ptr<Detail::EditProgram> Edit::Graph::Program() const {
    std::shared_ptr<Detail::EditProgram> program = m_Edit.lock();
    if (!program)
        throw std::logic_error("The Behavior Edit no longer exists.");
    return program;
}

inline Edit::Node Edit::Graph::Root() const {
    return Node{m_Edit, m_Scope, BML_BEHAVIOR_EDIT_GRAPH};
}

inline Edit::Node Edit::Graph::Require(Behavior::Selector selector,
                                      CKGUID prototype) const {
    NodePattern pattern(std::move(selector));
    pattern.Prototype(prototype);
    return Require(std::move(pattern));
}

inline Edit::Node Edit::Graph::Require(std::string_view name,
                                      CKGUID prototype) const {
    return Require(Behavior::Unique(name), prototype);
}

inline Edit::Node Edit::Graph::Require(CKGUID prototype) const {
    return Require(Behavior::Selector::Only(), prototype);
}

inline Edit::Node Edit::Graph::Require(NodePattern pattern) const {
    const auto edit = Program();
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REQUIRE_NODE);
    step.Pattern.emplace(std::move(pattern));
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Nodes Edit::Graph::Each(NodePattern pattern) const {
    const auto edit = Program();
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_EACH_NODE);
    step.Pattern.emplace(std::move(pattern));
    return Nodes{m_Edit, m_Scope, step.Result};
}

inline Edit::Nodes Edit::Graph::Each(std::string_view name) const {
    return Each(NodePattern(name));
}

inline Edit::Node Edit::Graph::Require(const Behavior::Node &node) const {
    const auto edit = Program();
    if (!node) {
        Edit::RejectLiveView(*edit, "Node");
        return {};
    }
    if (node.Index() < 0)
        return Root();
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REQUIRE_NODE);
    // A snapshot Node is identified by its native child position. Its name,
    // prototype, kind, and port shape are independent checks that protect the
    // author from binding that position to a different Behavior in a later
    // world. A name occurrence cannot serve as the position: occurrences are
    // evaluated after the other Pattern conditions have filtered candidates.
    NodePattern pattern(Behavior::At(node.Index()));
    pattern.m_Name.assign(node.Name());
    pattern.m_Prototype = node.Prototype();
    pattern.m_Kind = node.Kind();
    pattern.m_PortShape = node.Shape();
    step.Pattern.emplace(std::move(pattern));
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Link Edit::Graph::Require(const Behavior::Link &link) const {
    const auto edit = Program();
    if (!link) {
        Edit::RejectLiveView(*edit, "Link");
        return {};
    }
    const Behavior::Port source = link.Source();
    const Behavior::Port sink = link.Target();
    const Behavior::Node sourceNode{
        source.m_Graph, source.m_Graph->Ports[source.m_Index].Node};
    const Behavior::Node sinkNode{
        sink.m_Graph, sink.m_Graph->Ports[sink.m_Index].Node};
    Node from = Require(sourceNode);
    Node to = Require(sinkNode);
    const auto slot = [](const Behavior::Port &port) {
        return port.Name().empty()
            ? Behavior::At(port.Index())
            : Behavior::Named(port.Name(), port.Occurrence());
    };
    const Port sourcePort = source.Kind() == Behavior::SlotKind::In
        ? from.In(slot(source)) : from.Out(slot(source));
    const Port sinkPort = sink.Kind() == Behavior::SlotKind::In
        ? to.In(slot(sink)) : to.Out(slot(sink));
    return Between(sourcePort, sinkPort, link.InitialDelay());
}

inline Edit::Node Edit::Graph::Use(const Behavior::Node &node) const {
    const auto edit = Program();
    if (!node) {
        Edit::RejectLiveView(*edit, "Node");
        return {};
    }
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_USE_NODE);
    step.Object = node.Object();
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Link Edit::Graph::Use(const Behavior::Link &link) const {
    const auto edit = Program();
    if (!link) {
        Edit::RejectLiveView(*edit, "Link");
        return {};
    }
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_USE_LINK);
    step.Object = link.Object();
    return Link{m_Edit, m_Scope, step.Result};
}

inline Edit::Link Edit::Graph::Between(Port source, Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Flow source") ||
        !Edit::Require(*edit, m_Scope, sink, "Flow sink"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REQUIRE_LINK);
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    return Link{m_Edit, m_Scope, step.Result};
}

inline Edit::Link Edit::Graph::Between(Port source, Port sink,
                                      std::int32_t delay) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Flow source") ||
        !Edit::Require(*edit, m_Scope, sink, "Flow sink"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REQUIRE_LINK);
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    step.Flags |= BML_BEHAVIOR_EDIT_HAS_DELAY;
    step.Number = delay;
    return Link{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Next(Port source) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Next source"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_NEXT_NODE);
    step.Source = std::move(source);
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Next(Port source, NodePattern expected) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Next source"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_NEXT_NODE);
    step.Source = std::move(source);
    step.Pattern.emplace(std::move(expected));
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Next(
    Node source, Behavior::SlotSelector output) const {
    return Next(source.Out(std::move(output)));
}

inline Edit::Node Edit::Graph::Previous(Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, sink, "Previous sink"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_PREVIOUS_NODE);
    step.Sink = std::move(sink);
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Previous(Port sink, NodePattern expected) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, sink, "Previous sink"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_PREVIOUS_NODE);
    step.Sink = std::move(sink);
    step.Pattern.emplace(std::move(expected));
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Previous(
    Node sink, Behavior::SlotSelector input) const {
    return Previous(sink.In(std::move(input)));
}

inline Edit::Link Edit::Graph::Leaving(Port source) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Leaving source"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_LEAVING_LINK);
    step.Source = std::move(source);
    return Link{m_Edit, m_Scope, step.Result};
}

inline Edit::Link Edit::Graph::Leaving(
    Node source, Behavior::SlotSelector output) const {
    return Leaving(source.Out(std::move(output)));
}

inline Edit::Link Edit::Graph::Entering(Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, sink, "Entering sink"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_ENTERING_LINK);
    step.Sink = std::move(sink);
    return Link{m_Edit, m_Scope, step.Result};
}

inline Edit::Link Edit::Graph::Entering(
    Node sink, Behavior::SlotSelector input) const {
    return Entering(sink.In(std::move(input)));
}

inline Edit::Link Edit::Graph::To(Port source, Node target) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Link source") ||
        !Edit::Require(*edit, m_Scope, target, "Link target"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_LINK_TO_NODE);
    step.Source = std::move(source);
    step.Target = target.m_Id;
    return Link{m_Edit, m_Scope, step.Result};
}

inline Edit::Path Edit::Graph::Follow(Port source) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Path source"))
        return {};
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_FOLLOW);
    step.Source = std::move(source);
    return Path{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Add(const Block &block) const {
    const auto edit = Program();
    auto compiled = block.Compile();
    if (!compiled) {
        if (edit->Code == BML_OK) {
            edit->Code = compiled.Code();
            edit->Failure = compiled.GetStatus();
        }
        Detail::EditStep &failed = Edit::Define(
            *edit, m_Scope, BML_BEHAVIOR_EDIT_ADD_BLOCK);
        return Node{m_Edit, m_Scope, failed.Result};
    }
    if (edit->Session && edit->Session != block.m_Session &&
        edit->Code == BML_OK) {
        edit->Code = BML_ERROR_INVALID_PARAMETER;
        edit->Failure.Error = Behavior::Error::OwnerUnavailable;
        edit->Failure.Phase = Behavior::Phase::Edit;
        edit->Failure.Message =
            "Every Block in an Edit must belong to the same Session.";
    } else if (!edit->Session) {
        edit->Session = block.m_Session;
    }
    const std::shared_ptr<const Detail::CompiledBlock> compiledBlock =
        compiled.Value();
    if (!compiledBlock->Spec.PrototypeRef.Generation && edit->Code == BML_OK) {
        edit->Code = BML_ERROR_UNAVAILABLE;
        edit->Failure.Error = Behavior::Error::Unavailable;
        edit->Failure.Phase = Behavior::Phase::Prototype;
        edit->Failure.Prototype = compiledBlock->Spec.PrototypeRef.Id;
        edit->Failure.Message =
            "A Block must resolve its Prototype provider before it can be added to an Edit.";
    }
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_ADD_BLOCK);
    step.Block = compiledBlock;
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::AddGraph(std::string_view name,
                                       std::int32_t priority) const {
    const auto edit = Program();
    if (name.empty()) {
        if (edit->Code == BML_OK) {
            edit->Code = BML_ERROR_INVALID_PARAMETER;
            edit->Failure.Error = Behavior::Error::ValueInvalid;
            edit->Failure.Phase = Behavior::Phase::Edit;
            edit->Failure.Message = "A graph-backed Node requires a name.";
        }
        return {};
    }
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_ADD_GRAPH);
    step.Name.assign(name);
    step.Number = priority;
    return Node{m_Edit, m_Scope, step.Result};
}

inline Edit::Node Edit::Graph::Replace(Node target, const Block &block) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, target, "Replacement target"))
        return {};
    Node replacement = Add(block);
    if (!edit->Steps.empty()) {
        Detail::EditStep &step = edit->Steps.back();
        step.Kind = BML_BEHAVIOR_EDIT_REPLACE_BLOCK;
        step.Target = target.m_Id;
    }
    return replacement;
}

inline Edit::Graph Edit::Graph::Remove(Node target) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, target, "Removal target"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REMOVE_NODE, 0);
    step.Target = target.m_Id;
    return *this;
}

inline Edit::Operation Edit::Graph::AddOperation(
    CKGUID operation, CKGUID result, CKGUID input1, CKGUID input2) const {
    const auto edit = Program();
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_ADD_OPERATION);
    step.Operation = operation;
    step.OperationResult = result;
    step.OperationInput1 = input1;
    step.OperationInput2 = input2;
    return Operation{m_Edit, m_Scope, step.Result, result, input1, input2};
}

inline Edit::Port Edit::Graph::AppendIn(std::string_view name) const {
    return AppendIn(Root(), name);
}

inline Edit::Port Edit::Graph::AppendIn(Node owner,
                                       std::string_view name) const {
    return Edit::Append(
        Program(), m_Scope, std::move(owner), BML_BEHAVIOR_SLOT_IN,
        name, CKGUID(0, 0));
}

inline Edit::Port Edit::Graph::AppendOut(std::string_view name) const {
    return AppendOut(Root(), name);
}

inline Edit::Port Edit::Graph::AppendOut(Node owner,
                                        std::string_view name) const {
    return Edit::Append(
        Program(), m_Scope, std::move(owner), BML_BEHAVIOR_SLOT_OUT,
        name, CKGUID(0, 0));
}

inline Edit::Port Edit::Graph::AppendPin(std::string_view name,
                                        CKGUID type) const {
    return AppendPin(Root(), name, type);
}

inline Edit::Port Edit::Graph::AppendPin(Node owner, std::string_view name,
                                        CKGUID type) const {
    return Edit::Append(
        Program(), m_Scope, std::move(owner), BML_BEHAVIOR_SLOT_PIN,
        name, type);
}

inline Edit::Port Edit::Graph::AppendPout(std::string_view name,
                                         CKGUID type) const {
    return AppendPout(Root(), name, type);
}

inline Edit::Port Edit::Graph::AppendPout(Node owner, std::string_view name,
                                         CKGUID type) const {
    return Edit::Append(
        Program(), m_Scope, std::move(owner), BML_BEHAVIOR_SLOT_POUT,
        name, type);
}

inline Edit::Port Edit::Graph::AppendLocal(std::string_view name,
                                          CKGUID type) const {
    return AppendLocal(Root(), name, type);
}

inline Edit::Port Edit::Graph::AppendLocal(Node owner,
                                          std::string_view name,
                                          CKGUID type) const {
    return Edit::Append(
        Program(), m_Scope, std::move(owner), BML_BEHAVIOR_SLOT_LOCAL,
        name, type);
}

inline Edit::Graph Edit::Graph::Flow(Port source, Port sink,
                                     std::int32_t delay) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Flow source") ||
        !Edit::Require(*edit, m_Scope, sink, "Flow sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_FLOW, 0);
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    step.Number = delay;
    return *this;
}

inline Edit::Graph Edit::Graph::Flow(Ports sources, Port sink,
                                     std::int32_t delay) const {
    return Flow(std::move(sources.m_Port), std::move(sink), delay);
}

inline Edit::Graph Edit::Graph::Flow(Port source, Ports sinks,
                                     std::int32_t delay) const {
    return Flow(std::move(source), std::move(sinks.m_Port), delay);
}

inline Edit::Graph Edit::Graph::FlowCycle(Port source, Port sink,
                                          std::int32_t delay) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Flow source") ||
        !Edit::Require(*edit, m_Scope, sink, "Flow sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_FLOW, 0);
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    step.Number = delay;
    step.Flags |= BML_BEHAVIOR_EDIT_CONFIRM_CYCLE;
    return *this;
}

inline Edit::Graph Edit::Graph::FlowCycle(Ports sources, Port sink,
                                          std::int32_t delay) const {
    return FlowCycle(std::move(sources.m_Port), std::move(sink), delay);
}

inline Edit::Graph Edit::Graph::FlowCycle(Port source, Ports sinks,
                                          std::int32_t delay) const {
    return FlowCycle(std::move(source), std::move(sinks.m_Port), delay);
}

inline Edit::Graph Edit::Graph::Flow(Port source, Hook hook,
                                     Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Hook source") ||
        !Edit::Require(*edit, m_Scope, sink, "Hook sink")) {
        return *this;
    }
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_FLOW_HOOK, 0);
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    step.Hook = std::move(hook.m_Record);
    return *this;
}

inline Edit::Graph Edit::Graph::Set(Port target,
                                    Behavior::Value value) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, target, "Set target"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_SET_VALUE, 0);
    step.Sink = std::move(target);
    step.Value.emplace(std::move(value));
    return *this;
}

inline Edit::Graph Edit::Graph::Set(Ports targets,
                                    Behavior::Value value) const {
    return Set(std::move(targets.m_Port), std::move(value));
}

template <class T, class>
inline Edit::Graph Edit::Graph::Set(Port target, T &&value) const {
    return Set(std::move(target), Behavior::Value(std::forward<T>(value)));
}

template <class T, class>
inline Edit::Graph Edit::Graph::Set(Ports targets, T &&value) const {
    return Set(std::move(targets), Behavior::Value(std::forward<T>(value)));
}

inline Edit::Graph Edit::Graph::Bind(Port sink, Behavior::Value value) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, sink, "Bind sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_BIND_VALUE, 0);
    step.Sink = std::move(sink);
    step.Value.emplace(std::move(value));
    return *this;
}

inline Edit::Graph Edit::Graph::Bind(Ports sinks, Behavior::Value value) const {
    return Bind(std::move(sinks.m_Port), std::move(value));
}

template <class T, class>
inline Edit::Graph Edit::Graph::Bind(Ports sinks, T &&value) const {
    return Bind(std::move(sinks), Behavior::Value(std::forward<T>(value)));
}

template <class T, class>
inline Edit::Graph Edit::Graph::Bind(Port sink, T &&value) const {
    return Bind(std::move(sink), Behavior::Value(std::forward<T>(value)));
}

inline Edit::Graph Edit::Graph::Bind(Port sink, Port source) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, sink, "Bind sink") ||
        !Edit::Require(*edit, m_Scope, source, "Bind source"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_BIND_PORT, 0);
    step.Sink = std::move(sink);
    step.Source = std::move(source);
    return *this;
}

inline Edit::Graph Edit::Graph::Bind(Ports sinks, Port source) const {
    return Bind(std::move(sinks.m_Port), std::move(source));
}

inline Edit::Graph Edit::Graph::Share(Port sink, Port source) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, sink, "Share sink") ||
        !Edit::Require(*edit, m_Scope, source, "Share source"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_SHARE, 0);
    step.Sink = std::move(sink);
    step.Source = std::move(source);
    return *this;
}

inline Edit::Graph Edit::Graph::Share(Ports sinks, Port source) const {
    return Share(std::move(sinks.m_Port), std::move(source));
}

inline Edit::Graph Edit::Graph::Push(Port source, Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Push source") ||
        !Edit::Require(*edit, m_Scope, sink, "Push sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_PUSH, 0);
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    return *this;
}

inline Edit::Graph Edit::Graph::Push(Ports sources, Port sink) const {
    return Push(std::move(sources.m_Port), std::move(sink));
}

inline Edit::Graph Edit::Graph::Push(Port source, Ports sinks) const {
    return Push(std::move(source), std::move(sinks.m_Port));
}

inline Edit::Graph Edit::Graph::Tap(Port source, Hook hook) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, source, "Tap source"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_TAP, 0);
    step.Source = std::move(source);
    step.Hook = std::move(hook.m_Record);
    return *this;
}

inline Edit::Graph Edit::Graph::Tap(Ports sources, Hook hook) const {
    return Tap(std::move(sources.m_Port), std::move(hook));
}

inline Edit::Graph Edit::Graph::Before(Link link, Hook hook) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Before Link"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_BEFORE, 0);
    step.Target = link.m_Id;
    step.Hook = std::move(hook.m_Record);
    return *this;
}

inline Edit::Graph Edit::Graph::After(Path path, Hook hook) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, path, "After Path"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_AFTER, 0);
    step.Target = path.m_Id;
    step.Hook = std::move(hook.m_Record);
    return *this;
}

inline Edit::Graph Edit::Graph::After(Port source, Hook hook) const {
    return After(Follow(std::move(source)), std::move(hook));
}

inline Edit::Graph Edit::Graph::Splice(
    Link link, Node through, std::vector<PatchOrder> ordering) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Splice Link") ||
        !Edit::Require(*edit, m_Scope, through, "Splice Block"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_SPLICE, 0);
    step.Target = link.m_Id;
    step.Node = through.m_Id;
    step.Ordering = std::move(ordering);
    return *this;
}

inline Edit::Graph Edit::Graph::Splice(
    Link link, Port sink, Port source,
    std::vector<PatchOrder> ordering) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Splice Link") ||
        !Edit::Require(*edit, m_Scope, sink, "Splice input") ||
        !Edit::Require(*edit, m_Scope, source, "Splice output"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_SPLICE, 0);
    step.Target = link.m_Id;
    step.Sink = std::move(sink);
    step.Source = std::move(source);
    step.Ordering = std::move(ordering);
    return *this;
}

inline Edit::Graph Edit::Graph::Redirect(
    Link link, Port sink, std::vector<PatchOrder> ordering) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Redirect Link") ||
        !Edit::Require(*edit, m_Scope, sink, "Redirect sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REDIRECT, 0);
    step.Target = link.m_Id;
    step.Sink = std::move(sink);
    step.Ordering = std::move(ordering);
    return *this;
}

inline Edit::Graph Edit::Graph::Reconnect(
    Link link, Port source, Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Reconnect Link") ||
        !Edit::Require(*edit, m_Scope, source, "Reconnect source") ||
        !Edit::Require(*edit, m_Scope, sink, "Reconnect sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_RECONNECT, 0);
    step.Target = link.m_Id;
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    return *this;
}

inline Edit::Graph Edit::Graph::ReconnectCycle(
    Link link, Port source, Port sink) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Reconnect Link") ||
        !Edit::Require(*edit, m_Scope, source, "Reconnect source") ||
        !Edit::Require(*edit, m_Scope, sink, "Reconnect sink"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_RECONNECT, 0);
    step.Target = link.m_Id;
    step.Source = std::move(source);
    step.Sink = std::move(sink);
    step.Flags |= BML_BEHAVIOR_EDIT_CONFIRM_CYCLE;
    return *this;
}

inline Edit::Graph Edit::Graph::Redirect(
    Link link, Link destination, std::vector<PatchOrder> ordering) const {
    const auto edit = Program();
    if (!Edit::Require(*edit, m_Scope, link, "Redirect Link") ||
        !Edit::Require(*edit, m_Scope, destination,
                       "Redirect destination Link"))
        return *this;
    Detail::EditStep &step = Edit::Define(
        *edit, m_Scope, BML_BEHAVIOR_EDIT_REDIRECT_TO_LINK, 0);
    step.Target = link.m_Id;
    step.Node = destination.m_Id;
    step.Ordering = std::move(ordering);
    return *this;
}

inline void Edit::Encode(Detail::EditWire &out) const {
    out = Detail::EditWire{};
    // Pool indices are one-based so that zero can mean absent.
    const auto push = [](auto &pool, auto record) {
        pool.push_back(std::move(record));
        return static_cast<std::uint32_t>(pool.size());
    };
    const auto port = [&](const Port &source) -> std::uint32_t {
        if (!source.m_Id)
            return 0;
        BML_BehaviorPortRef record{};
        record.StructSize = sizeof(record);
        record.Graph = source.m_Scope;
        record.Handle = source.m_Id;
        record.Kind = source.m_Kind;
        record.Type = Detail::WireGuid(source.m_Type);
        record.Slot = Detail::Wire::From(source.m_Slot);
        return push(out.Ports, record);
    };
    const auto pattern = [&](const NodePattern &source) {
        BML_BehaviorNodePattern record{};
        record.StructSize = sizeof(record);
        record.Kind = source.m_Kind
            ? static_cast<std::uint32_t>(*source.m_Kind) : 0;
        record.Selector = Detail::Wire::From(source.m_Selector);
        record.Prototype = Detail::WireGuid(source.m_Prototype);
        record.Shape = source.m_PortShape;
        record.Name = Detail::Text(source.m_Name);
        return push(out.Patterns, record);
    };

    for (const Detail::EditStep &step : m_Program->Steps) {
        BML_BehaviorEditStep wire{};
        wire.StructSize = sizeof(wire);
        wire.Kind = step.Kind;
        wire.Graph = step.Graph;
        wire.Result = step.Result;
        wire.Flags = step.Flags;
        wire.Target = step.Target;
        wire.Node = step.Node;
        wire.Source = port(step.Source);
        wire.Sink = port(step.Sink);
        wire.SlotKind = step.SlotKind;
        wire.Number = step.Number;
        wire.Type = Detail::WireGuid(step.Type);
        wire.Name = Detail::Text(step.Name);
        if (step.Pattern) {
            wire.Operand = pattern(*step.Pattern);
        } else if (step.Block) {
            wire.Operand = push(out.Blocks, step.Block->Wire);
        } else if (step.Value) {
            wire.Operand = push(out.Values, Detail::Wire::From(*step.Value));
        } else if (step.Hook) {
            wire.Operand = push(out.Hooks, step.Hook->Function);
        } else if (step.Kind == BML_BEHAVIOR_EDIT_USE_NODE ||
                   step.Kind == BML_BEHAVIOR_EDIT_USE_LINK) {
            wire.Operand = push(out.Objects, step.Object);
        } else if (step.Kind == BML_BEHAVIOR_EDIT_ADD_OPERATION) {
            BML_BehaviorOperationSpec operation{};
            operation.StructSize = sizeof(operation);
            operation.Operation = Detail::WireGuid(step.Operation);
            operation.Result = Detail::WireGuid(step.OperationResult);
            operation.Input1 = Detail::WireGuid(step.OperationInput1);
            operation.Input2 = Detail::WireGuid(step.OperationInput2);
            wire.Operand = push(out.Operations, operation);
        } else if (!step.Ordering.empty()) {
            wire.Operand = static_cast<std::uint32_t>(out.Orders.size() + 1);
            wire.Number = static_cast<std::int32_t>(step.Ordering.size());
            for (const PatchOrder &order : step.Ordering) {
                BML_BehaviorEditOrder record{};
                record.StructSize = sizeof(record);
                record.Kind = order.Kind;
                record.Owner = Detail::Text(order.Owner);
                record.Name = Detail::Text(order.Name);
                out.Orders.push_back(record);
            }
        }
        out.Steps.push_back(wire);

        if (!step.Pattern)
            continue;
        for (const NodePattern::PortCount &condition :
             step.Pattern->m_Counts) {
            BML_BehaviorEditStep count{};
            count.StructSize = sizeof(count);
            count.Kind = BML_BEHAVIOR_EDIT_PATTERN_PORT_COUNT;
            count.Graph = step.Graph;
            count.Target = step.Result;
            count.SlotKind = static_cast<std::uint32_t>(condition.Kind);
            count.Number = condition.Count;
            out.Steps.push_back(count);
        }
        for (const NodePattern::PortValue &condition :
             step.Pattern->m_Values) {
            BML_BehaviorPortRef sink{};
            sink.StructSize = sizeof(sink);
            sink.Graph = step.Graph;
            sink.Handle = step.Result;
            sink.Kind = static_cast<std::uint32_t>(condition.Kind);
            sink.Type = Detail::WireGuid(condition.Expected.Type());
            sink.Slot = Detail::Wire::From(condition.Slot);
            BML_BehaviorEditStep value{};
            value.StructSize = sizeof(value);
            value.Kind = BML_BEHAVIOR_EDIT_PATTERN_PORT_VALUE;
            value.Graph = step.Graph;
            value.Target = step.Result;
            value.Sink = push(out.Ports, sink);
            value.Operand = push(
                out.Values, Detail::Wire::From(condition.Expected));
            out.Steps.push_back(value);
        }
    }
}

inline Result<void> Edit::Validate(
    const std::shared_ptr<Detail::SessionState> &session) const {
    if (!m_Program)
        return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER);
    if (m_Program->Code != BML_OK)
        return Result<void>::Failure(
            m_Program->Code, m_Program->Failure);
    if (!session || !session->Api || !session->Handle)
        return Result<void>::Failure(BML_ERROR_INVALID_HANDLE);
    if (m_Program->Session && m_Program->Session != session) {
        Status status;
        status.Error = Behavior::Error::OwnerUnavailable;
        status.Phase = Behavior::Phase::Edit;
        status.Message =
            "The Edit and its destination belong to different Sessions.";
        return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER,
                                     std::move(status));
    }
    return Result<void>::Success();
}

inline Result<void> Edit::ValidatePlan(
    const std::shared_ptr<Detail::SessionState> &session) const {
    Result<void> valid = Validate(session);
    if (!valid)
        return valid;
    for (const Detail::EditStep &step : m_Program->Steps) {
        bool liveReference =
            step.Kind == BML_BEHAVIOR_EDIT_USE_NODE ||
            step.Kind == BML_BEHAVIOR_EDIT_USE_LINK ||
            (step.Value && step.Value->Kind() == ValueKind::Object &&
             !step.Value->IsNull());
        if (step.Block) {
            const Detail::BlockSpec &block = step.Block->Spec;
            liveReference = liveReference ||
                (block.TargetKind == BML_BEHAVIOR_TARGET_OBJECT &&
                 Detail::ValidObjectRef(block.TargetObject));
            const auto containsObject = [](const auto &values) {
                return std::any_of(values.begin(), values.end(),
                    [](const SlotValue &value) {
                        return value.Data.Kind() == ValueKind::Object &&
                            !value.Data.IsNull();
                    });
            };
            liveReference = liveReference || containsObject(block.Pins) ||
                containsObject(block.Locals);
            for (const auto &stage : block.Settings)
                liveReference = liveReference || containsObject(stage);
        }
        if (!liveReference)
            continue;
        Status status;
        status.Error = Behavior::Error::WorldBoundValue;
        status.Phase = Behavior::Phase::Edit;
        status.Message =
            "A Plan cannot retain an object reference from one live world.";
        return Result<void>::Failure(BML_ERROR_INVALID_PARAMETER,
                                     std::move(status));
    }
    return Result<void>::Success();
}

inline Result<Behavior::Script> Session::CreateScript(
    BML_ObjectRef owner, std::string_view name, const Edit &body,
    std::int32_t priority) const {
    if (!*this)
        return Result<Behavior::Script>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_State->Api, BML_BehaviorInterfaceV2, CreateScript) ||
        !owner.Domain)
        return Result<Behavior::Script>::Failure(
            owner.Domain ? BML_ERROR_VERSION_MISMATCH
                         : BML_ERROR_INVALID_PARAMETER);

    Result<void> valid = body.Validate(m_State);
    if (!valid)
        return Result<Behavior::Script>::Failure(
            valid.Code(), valid.GetStatus());
    try {
        Detail::EditWire program;
        body.Encode(program);
        BML_BehaviorScriptSpec spec{};
        spec.StructSize = sizeof(spec);
        spec.Owner = owner;
        spec.Name = Detail::Text(name);
        spec.Priority = priority;
        spec.Program = program.Record();
        BML_BehaviorScript handle = nullptr;
        BML_BehaviorScriptInfo info{};
        info.StructSize = sizeof(info);
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            m_State->Api->CreateScript(
                m_State->Handle, &spec, &handle, &info, &status), status);
        Behavior::Script owned(m_State, handle, info.Root);
        if (code != BML_OK || !handle)
            return Result<Behavior::Script>::Failure(
                code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code,
                Detail::ReadStatus(status));
        if (!Detail::ValidScriptInfo(info) ||
            !Detail::SameScriptObject(info.Owner, owner))
            return Result<Behavior::Script>::Failure(
                BML_ERROR_MALFORMED_MESSAGE,
                Detail::ReadStatus(status));
        return Result<Behavior::Script>::Success(
            std::move(owned), Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Behavior::Script>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Behavior::Script>::Failure(BML_ERROR_FAIL);
    }
}

template <class Function, class>
inline Hook::Hook(Function &&callback) {
    using Holder = Detail::HookFunction<Function>;
    auto holder = std::make_unique<Holder>(std::forward<Function>(callback));
    auto record = std::make_shared<Detail::HookHolder>();
    record->Function.StructSize = sizeof(record->Function);
    record->Function.State = holder.get();
    record->Function.Retain = &Holder::Retain;
    record->Function.Release = &Holder::Release;
    record->Function.Invoke = &Holder::Invoke;
    (void) holder.release();
    m_Record = std::move(record);
}

inline Hook::operator bool() const noexcept {
    return m_Record != nullptr;
}

inline Plan::~Plan() {
    (void) Close();
}

inline Plan::Plan(Plan &&other) noexcept
    : m_Session(std::move(other.m_Session)),
      m_Handle(std::exchange(other.m_Handle, nullptr)),
      m_Rules(std::move(other.m_Rules)),
      m_NextBinding(std::exchange(other.m_NextBinding, 1)) {}

inline Plan &Plan::operator=(Plan &&other) noexcept {
    if (this != &other) {
        Plan previous(std::move(*this));
        m_Session = std::move(other.m_Session);
        m_Handle = std::exchange(other.m_Handle, nullptr);
        m_Rules = std::move(other.m_Rules);
        m_NextBinding = std::exchange(other.m_NextBinding, 1);
    }
    return *this;
}

inline Plan::operator bool() const noexcept {
    return m_Session && m_Session->Api && m_Session->Handle && m_Handle;
}

template <class First, class... More>
inline Result<PlanInfo> Plan::Replace(First &&first, More &&...more) {
    static_assert(
        std::is_same_v<std::decay_t<First>, Detail::PlanRule> &&
            (std::is_same_v<std::decay_t<More>, Detail::PlanRule> && ...),
        "Behavior Plan::Replace expects On(Scripts, Edit) entries.");
    std::vector<Detail::PlanRule> rules;
    try {
        rules.reserve(1 + sizeof...(more));
        rules.push_back(std::forward<First>(first));
        (rules.push_back(std::forward<More>(more)), ...);
    } catch (const std::bad_alloc &) {
        return Result<PlanInfo>::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
    return Replace(std::move(rules));
}

inline Result<PlanInfo> Plan::Info() const {
    if (!*this)
        return Result<PlanInfo>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorPlanInfo wire{};
    wire.StructSize = sizeof(wire);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->ReadPlan(
            m_Session->Handle, m_Handle, &wire, &status),
        status);
    if (code != BML_OK)
        return Result<PlanInfo>::Failure(code, Detail::ReadStatus(status));
    return Detail::CompletePlanInfo(m_Session, m_Handle, wire, status);
}

inline Result<CloseState> Plan::Close() noexcept {
    if (!m_Handle) {
        m_Session.reset();
        m_Rules.clear();
        m_NextBinding = 1;
        return Result<CloseState>::Success(CloseState::Closed);
    }
    if (!m_Session || !m_Session->Api || !m_Session->Handle)
        return Result<CloseState>::Failure(BML_ERROR_INVALID_HANDLE);
    const int code = m_Session->Api->ClosePlan(m_Session->Handle, m_Handle);
    if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE) {
        m_Handle = nullptr;
        m_Session.reset();
        m_Rules.clear();
        m_NextBinding = 1;
        return Result<CloseState>::Success(CloseState::Closed);
    }
    if (code == BML_ERROR_BUSY)
        return Result<CloseState>::Success(CloseState::Closing);
    try {
        const auto info = Info();
        if (info) {
            if (info->RestoreFailure.Error != Error::None)
                return Result<CloseState>::Failure(
                    code, info->RestoreFailure);
            if (info->LastStatus.Error != Error::None)
                return Result<CloseState>::Failure(code, info->LastStatus);
        }
    } catch (...) {
        // Close remains noexcept; the original ABI error is still useful when
        // the optional diagnostic read cannot allocate.
    }
    return Result<CloseState>::Failure(code);
}

inline Plan::Plan(std::shared_ptr<Detail::SessionState> session,
                  BML_BehaviorPlan handle,
                  std::vector<Detail::PlanSymbols> rules)
    : m_Session(std::move(session)), m_Handle(handle),
      m_Rules(std::move(rules)) {
    for (const Detail::PlanSymbols &rule : m_Rules) {
        if (rule.Binding == (std::numeric_limits<std::uint64_t>::max)()) {
            m_NextBinding = 0;
            break;
        }
        m_NextBinding = (std::max)(m_NextBinding, rule.Binding + 1);
    }
}

inline Patch::~Patch() {
    (void) Close();
}

inline Patch::Patch(Patch &&other) noexcept
    : m_Session(std::move(other.m_Session)),
      m_Handle(std::exchange(other.m_Handle, nullptr)),
      m_Edits(std::move(other.m_Edits)),
      m_NextBinding(std::exchange(other.m_NextBinding, 1)) {}

inline Patch &Patch::operator=(Patch &&other) noexcept {
    if (this != &other) {
        Patch previous(std::move(*this));
        m_Session = std::move(other.m_Session);
        m_Handle = std::exchange(other.m_Handle, nullptr);
        m_Edits = std::move(other.m_Edits);
        m_NextBinding = std::exchange(other.m_NextBinding, 1);
    }
    return *this;
}

inline Patch::operator bool() const noexcept {
    return m_Session && m_Session->Api && m_Session->Handle && m_Handle;
}

template <class First, class... More>
inline Result<PatchInfo> Patch::Replace(First &&first, More &&...more) {
    static_assert(
        std::is_same_v<std::decay_t<First>, Detail::PatchTarget> &&
            (std::is_same_v<std::decay_t<More>, Detail::PatchTarget> && ...),
        "Behavior Patch::Replace expects On(Graph, Edit) entries.");
    std::vector<Detail::PatchTarget> targets;
    try {
        targets.reserve(1 + sizeof...(more));
        targets.push_back(std::forward<First>(first));
        (targets.push_back(std::forward<More>(more)), ...);
    } catch (const std::bad_alloc &) {
        return Result<PatchInfo>::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
    return Replace(std::move(targets));
}

inline Result<PatchInfo> Patch::Info() const {
    if (!*this)
        return Result<PatchInfo>::Failure(BML_ERROR_INVALID_HANDLE);
    BML_BehaviorPatchInfo wire{};
    wire.StructSize = sizeof(wire);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->ReadPatch(
            m_Session->Handle, m_Handle, &wire, &status),
        status);
    if (code != BML_OK)
        return Result<PatchInfo>::Failure(code, Detail::ReadStatus(status));
    return Detail::CompletePatchInfo(m_Session, m_Handle, wire, status);
}

inline Result<BML_ObjectRef> Patch::ResolveHandle(
    const BML_BehaviorNodeRef &node) const {
    if (!*this)
        return Result<BML_ObjectRef>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       ResolvePatchNode))
        return Result<BML_ObjectRef>::Failure(BML_ERROR_VERSION_MISMATCH);
    BML_ObjectRef reference{};
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->ResolvePatchNode(
            m_Session->Handle, m_Handle, &node, &reference, &status),
        status);
    if (code != BML_OK)
        return Result<BML_ObjectRef>::Failure(
            code, Detail::ReadStatus(status));
    if (!Detail::ValidObjectRef(reference) || !reference.Domain)
        return Result<BML_ObjectRef>::Failure(
            BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
    return Result<BML_ObjectRef>::Success(
        reference, Detail::ReadStatus(status));
}

inline Result<CloseState> Patch::Close() noexcept {
    if (!m_Handle) {
        m_Session.reset();
        m_Edits.clear();
        m_NextBinding = 1;
        return Result<CloseState>::Success(CloseState::Closed);
    }
    if (!m_Session || !m_Session->Api || !m_Session->Handle)
        return Result<CloseState>::Failure(BML_ERROR_INVALID_HANDLE);
    const int code = m_Session->Api->ClosePatch(m_Session->Handle, m_Handle);
    if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE) {
        m_Handle = nullptr;
        m_Session.reset();
        m_Edits.clear();
        m_NextBinding = 1;
        return Result<CloseState>::Success(CloseState::Closed);
    }
    if (code == BML_ERROR_BUSY)
        return Result<CloseState>::Success(CloseState::Closing);
    try {
        const auto info = Info();
        if (info) {
            if (info->RestoreFailure.Error != Error::None)
                return Result<CloseState>::Failure(
                    code, info->RestoreFailure);
            if (info->LastStatus.Error != Error::None)
                return Result<CloseState>::Failure(code, info->LastStatus);
        }
    } catch (...) {
        // Close remains noexcept; the original ABI error is still useful when
        // the optional diagnostic read cannot allocate.
    }
    return Result<CloseState>::Failure(code);
}

inline Patch::Patch(std::shared_ptr<Detail::SessionState> session,
                    BML_BehaviorPatch handle,
                    std::vector<Detail::PatchSymbols> edits)
    : m_Session(std::move(session)), m_Handle(handle),
      m_Edits(std::move(edits)) {
    for (const Detail::PatchSymbols &edit : m_Edits) {
        if (edit.Binding == (std::numeric_limits<std::uint64_t>::max)()) {
            m_NextBinding = 0;
            break;
        }
        m_NextBinding = (std::max)(m_NextBinding, edit.Binding + 1);
    }
}

inline auto On(const Graph &graph, const Edit &edit) {
    Detail::PatchTarget target;
    target.Session = graph.m_Session;
    target.Graph = graph.m_Root;
    target.Fingerprint = graph.m_Fingerprint;
    target.Symbols = edit.m_Program;
    if (graph.m_View != View::Logical || !target.Graph.Domain) {
        target.Code = BML_ERROR_INVALID_PARAMETER;
        target.Failure.Error = Error::GraphLocalityInvalid;
        target.Failure.Phase = Phase::Edit;
        target.Failure.Message =
            "A Patch target must be a logical Graph snapshot.";
        return target;
    }
    if (!edit.m_Program) {
        target.Code = BML_ERROR_INVALID_PARAMETER;
        target.Failure.Error = Error::GraphLocalityInvalid;
        target.Failure.Phase = Phase::Edit;
        target.Failure.Message = "The Behavior Edit no longer exists.";
        return target;
    }
    try {
        target.Body = edit.Snapshot();
    } catch (const std::bad_alloc &) {
        target.Code = BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        target.Code = BML_ERROR_FAIL;
    }
    return target;
}

inline auto On(const Scripts &scripts, const Edit &edit) {
    Detail::PlanRule target;
    target.Targets = scripts.m_Count;
    target.Script = scripts.m_Name;
    target.Symbols = edit.m_Program;
    if (!edit.m_Program) {
        target.Code = BML_ERROR_INVALID_PARAMETER;
        target.Failure.Error = Error::GraphLocalityInvalid;
        target.Failure.Phase = Phase::Edit;
        target.Failure.Message = "The Behavior Edit no longer exists.";
        return target;
    }
    try {
        target.Body = edit.Snapshot();
    } catch (const std::bad_alloc &) {
        target.Code = BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        target.Code = BML_ERROR_FAIL;
    }
    return target;
}

namespace Detail {

struct PatchWire {
    std::vector<EditWire> Programs;
    std::vector<BML_BehaviorGraphEdit> Targets;
    std::vector<PatchSymbols> Symbols;

    [[nodiscard]] static Result<PatchWire> Compile(
        const std::shared_ptr<SessionState> &session,
        const std::vector<PatchTarget> &targets,
        bool verifySnapshots, std::uint64_t firstBinding = 1) {
        if (!firstBinding || static_cast<std::uint64_t>(targets.size()) >
                (std::numeric_limits<std::uint64_t>::max)() - firstBinding + 1)
            return Result<PatchWire>::Failure(BML_ERROR_INVALID_PARAMETER);
        PatchWire wire;
        wire.Programs.reserve(targets.size());
        wire.Targets.reserve(targets.size());
        wire.Symbols.reserve(targets.size());

        std::uint64_t binding = firstBinding;
        for (std::size_t targetIndex = 0; targetIndex < targets.size();
             ++targetIndex) {
            const PatchTarget &target = targets[targetIndex];
            if (target.Code != BML_OK)
                return Result<PatchWire>::Failure(
                    target.Code, target.Failure);
            if (!target.Body || !target.Symbols || target.Session != session ||
                !target.Graph.Domain)
                return Result<PatchWire>::Failure(
                    BML_ERROR_INVALID_PARAMETER);

            if (verifySnapshots) {
                Result<Graph> current = Graph::Read(
                    session, target.Graph, View::Logical);
                if (!current)
                    return Result<PatchWire>::Failure(
                        current.Code(), current.GetStatus());
                if (current->Fingerprint() != target.Fingerprint) {
                    Status changed;
                    changed.Error = Error::GraphChanged;
                    changed.Phase = Phase::Edit;
                    changed.Message =
                        "The logical Graph changed after this snapshot was read.";
                    return Result<PatchWire>::Failure(
                        BML_ERROR_BUSY, std::move(changed));
                }
            }

            Result<void> valid = target.Body->Validate(session);
            if (!valid)
                return Result<PatchWire>::Failure(
                    valid.Code(), valid.GetStatus());

            wire.Programs.emplace_back();
            target.Body->Encode(wire.Programs.back());

            BML_BehaviorGraphEdit edit{};
            edit.StructSize = sizeof(edit);
            edit.Graph = target.Graph;
            edit.Fingerprint = target.Fingerprint;
            edit.Binding = binding;
            edit.Program = wire.Programs.back().Record();
            wire.Targets.push_back(edit);
            wire.Symbols.push_back(
                {target.Symbols, binding,
                 target.Body->m_Program->NextHandle});
            if (targetIndex + 1 < targets.size())
                ++binding;
        }
        return Result<PatchWire>::Success(std::move(wire));
    }
};

struct PlanWire {
    std::vector<EditWire> Programs;
    std::vector<BML_BehaviorScriptEdit> Rules;
    std::vector<PlanSymbols> Symbols;

    [[nodiscard]] static Result<PlanWire> Compile(
        const std::shared_ptr<SessionState> &session,
        const std::vector<PlanRule> &rules,
        std::uint64_t firstBinding = 1) {
        if (!firstBinding || static_cast<std::uint64_t>(rules.size()) >
                (std::numeric_limits<std::uint64_t>::max)() - firstBinding + 1)
            return Result<PlanWire>::Failure(BML_ERROR_INVALID_PARAMETER);
        PlanWire wire;
        wire.Programs.reserve(rules.size());
        wire.Rules.reserve(rules.size());
        wire.Symbols.reserve(rules.size());
        std::uint64_t binding = firstBinding;
        for (std::size_t ruleIndex = 0; ruleIndex < rules.size();
             ++ruleIndex) {
            const PlanRule &rule = rules[ruleIndex];
            if (rule.Code != BML_OK)
                return Result<PlanWire>::Failure(
                    rule.Code, rule.Failure);
            if (!rule.Body || !rule.Symbols || rule.Script.empty())
                return Result<PlanWire>::Failure(
                    BML_ERROR_INVALID_PARAMETER);

            Result<void> valid = rule.Body->ValidatePlan(session);
            if (!valid)
                return Result<PlanWire>::Failure(
                    valid.Code(), valid.GetStatus());

            wire.Programs.emplace_back();
            rule.Body->Encode(wire.Programs.back());

            BML_BehaviorScriptEdit edit{};
            edit.StructSize = sizeof(edit);
            edit.Targets = rule.Targets;
            edit.Script = Detail::Text(rule.Script);
            edit.Binding = binding;
            edit.Program = wire.Programs.back().Record();
            wire.Rules.push_back(edit);
            wire.Symbols.push_back(
                {rule.Symbols, binding,
                 rule.Body->m_Program->NextHandle});
            if (ruleIndex + 1 < rules.size())
                ++binding;
        }
        return Result<PlanWire>::Success(std::move(wire));
    }
};

} // namespace Detail

inline Result<const Detail::PatchSymbols *> Patch::PublishedSymbols(
    const std::weak_ptr<Detail::EditProgram> &edit) const {
    using Found = Result<const Detail::PatchSymbols *>;
    const auto authored = edit.lock();
    for (auto it = m_Edits.rbegin(); it != m_Edits.rend(); ++it) {
        if (it->Edit != authored)
            continue;
        // A queued replacement can still fall back. The root symbol exists
        // in every definition, including edits containing only Ports.
        const bool hasOlder = std::any_of(std::next(it), m_Edits.rend(),
            [&](const Detail::PatchSymbols &older) { return older.Edit == authored; });
        if (hasOlder) {
            BML_BehaviorNodeRef root{};
            root.StructSize = sizeof(root);
            root.Graph = root.Handle = BML_BEHAVIOR_EDIT_GRAPH;
            root.Binding = it->Binding;
            auto current = ResolveHandle(root);
            if (!current) {
                if (current.GetStatus().Error == Error::QueryNotFound)
                    continue;
                return Found::Failure(current.Code(), current.GetStatus());
            }
        }
        return Found::Success(&*it);
    }
    return Found::Failure(BML_ERROR_INVALID_PARAMETER);
}

template <class Handle>
Result<BML_ObjectRef> Patch::Resolve(const Handle &node) const {
    static_assert(std::is_same_v<std::decay_t<Handle>, Edit::Node>,
                  "A Behavior Patch resolves only an Edit::Node.");
    if (!*this)
        return Result<BML_ObjectRef>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto binding = PublishedSymbols(node.m_Edit);
    if (!binding && binding.Code() != BML_ERROR_INVALID_PARAMETER)
        return Result<BML_ObjectRef>::Failure(binding.Code(), binding.GetStatus());
    const auto *symbols = binding ? binding.Value() : nullptr;
    if (!symbols || !node.m_Id || node.m_Id >= symbols->HandleLimit ||
        node.m_Scope >= symbols->HandleLimit) {
        Status status;
        status.Error = Behavior::Error::GraphLocalityInvalid;
        status.Phase = Behavior::Phase::Edit;
        status.Message =
            "The symbolic Node is not part of this submitted Behavior Edit.";
        return Result<BML_ObjectRef>::Failure(BML_ERROR_INVALID_PARAMETER,
                                               std::move(status));
    }
    BML_BehaviorNodeRef wire{};
    wire.StructSize = sizeof(wire);
    wire.Graph = node.m_Scope;
    wire.Handle = node.m_Id;
    wire.Binding = symbols->Binding;
    return ResolveHandle(wire);
}

template <class Handle>
Result<BML_BehaviorPortRef> Patch::ResolvePort(const Handle &port) const {
    static_assert(std::is_same_v<std::decay_t<Handle>, Edit::Port>,
                  "A Behavior Patch reads and writes only an Edit::Port.");
    if (!*this)
        return Result<BML_BehaviorPortRef>::Failure(BML_ERROR_INVALID_HANDLE);
    const auto binding = PublishedSymbols(port.m_Edit);
    if (!binding && binding.Code() != BML_ERROR_INVALID_PARAMETER)
        return Result<BML_BehaviorPortRef>::Failure(binding.Code(), binding.GetStatus());
    const auto *symbols = binding ? binding.Value() : nullptr;
    if (!symbols || !port.m_Id || port.m_Id >= symbols->HandleLimit ||
        port.m_Scope >= symbols->HandleLimit) {
        Status status;
        status.Error = Behavior::Error::GraphLocalityInvalid;
        status.Phase = Behavior::Phase::Edit;
        status.Message =
            "The symbolic Port is not part of this submitted Behavior Edit.";
        return Result<BML_BehaviorPortRef>::Failure(
            BML_ERROR_INVALID_PARAMETER, std::move(status));
    }
    BML_BehaviorPortRef wire{};
    wire.StructSize = sizeof(wire);
    wire.Graph = port.m_Scope;
    wire.Handle = port.m_Id;
    wire.Kind = port.m_Kind;
    wire.Binding = symbols->Binding;
    wire.Type = Detail::WireGuid(port.m_Type);
    wire.Slot = Detail::Wire::From(port.m_Slot);
    return Result<BML_BehaviorPortRef>::Success(wire);
}

inline Plan::Instance::operator bool() const noexcept {
    return m_Session && m_Session->Api && m_Session->Handle && m_Plan &&
        m_Wire.StructSize >= sizeof(m_Wire) && !m_Edit.expired() &&
        m_HandleLimit;
}

inline Result<BML_BehaviorPortRef> Plan::Instance::ResolvePort(
    const Edit::Port &port) const {
    if (!*this)
        return Result<BML_BehaviorPortRef>::Failure(BML_ERROR_INVALID_HANDLE);
    const std::weak_ptr<Detail::EditProgram> definition = m_Edit;
    const std::owner_less<std::weak_ptr<Detail::EditProgram>> before;
    if (!port.m_Id || port.m_Id >= m_HandleLimit ||
        port.m_Scope >= m_HandleLimit || before(definition, port.m_Edit) ||
        before(port.m_Edit, definition)) {
        Status status;
        status.Error = Behavior::Error::GraphLocalityInvalid;
        status.Phase = Behavior::Phase::Edit;
        status.Message =
            "The symbolic Port is not part of this installed Behavior Plan rule.";
        return Result<BML_BehaviorPortRef>::Failure(
            BML_ERROR_INVALID_PARAMETER, std::move(status));
    }
    BML_BehaviorPortRef wire{};
    wire.StructSize = sizeof(wire);
    wire.Graph = port.m_Scope;
    wire.Handle = port.m_Id;
    wire.Kind = port.m_Kind;
    wire.Binding = m_Wire.Binding;
    wire.Type = Detail::WireGuid(port.m_Type);
    wire.Slot = Detail::Wire::From(port.m_Slot);
    return Result<BML_BehaviorPortRef>::Success(wire);
}

inline Result<ObjectRef> Plan::Instance::Resolve(
    const Edit::Node &node) const {
    if (!*this)
        return Result<ObjectRef>::Failure(BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       ResolvePlanInstanceNode))
        return Result<ObjectRef>::Failure(BML_ERROR_VERSION_MISMATCH);
    const std::weak_ptr<Detail::EditProgram> definition = m_Edit;
    const std::owner_less<std::weak_ptr<Detail::EditProgram>> before;
    if (!node.m_Id || node.m_Id >= m_HandleLimit ||
        node.m_Scope >= m_HandleLimit || before(definition, node.m_Edit) ||
        before(node.m_Edit, definition)) {
        Status status;
        status.Error = Behavior::Error::GraphLocalityInvalid;
        status.Phase = Behavior::Phase::Edit;
        status.Message =
            "The symbolic Node is not part of this installed Behavior Plan rule.";
        return Result<ObjectRef>::Failure(BML_ERROR_INVALID_PARAMETER,
                                           std::move(status));
    }
    ObjectRef reference{};
    BML_BehaviorNodeRef wire{};
    wire.StructSize = sizeof(wire);
    wire.Graph = node.m_Scope;
    wire.Handle = node.m_Id;
    wire.Binding = m_Wire.Binding;
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->ResolvePlanInstanceNode(
            m_Session->Handle, m_Plan, &m_Wire, &wire,
            &reference, &status),
        status);
    if (code != BML_OK)
        return Result<ObjectRef>::Failure(code, Detail::ReadStatus(status));
    if (!Detail::ValidObjectRef(reference) || !reference.Domain)
        return Result<ObjectRef>::Failure(
            BML_ERROR_MALFORMED_MESSAGE, Detail::ReadStatus(status));
    return Result<ObjectRef>::Success(reference, Detail::ReadStatus(status));
}

inline Result<std::vector<Plan::Instance>> Plan::Instances() const {
    if (!*this)
        return Result<std::vector<Plan::Instance>>::Failure(
            BML_ERROR_INVALID_HANDLE);
    if (!BML_IFACE_HAS(m_Session->Api, BML_BehaviorInterfaceV2,
                       ReadPlanInstances))
        return Result<std::vector<Plan::Instance>>::Failure(
            BML_ERROR_VERSION_MISMATCH);
    try {
        BML_BehaviorStatus status = Detail::EmptyStatus();
        std::uint32_t count = 0;
        int code = Detail::WireCode(
            m_Session->Api->ReadPlanInstances(
                m_Session->Handle, m_Handle, nullptr, 0,
                sizeof(BML_BehaviorPlanInstance), &count, &status),
            status);
        if (code != BML_OK && code != BML_ERROR_BUFFER_TOO_SMALL)
            return Result<std::vector<Plan::Instance>>::Failure(
                code, Detail::ReadStatus(status));

        std::vector<BML_BehaviorPlanInstance> records(count);
        if (count) {
            status = Detail::EmptyStatus();
            std::uint32_t written = 0;
            code = Detail::WireCode(
                m_Session->Api->ReadPlanInstances(
                    m_Session->Handle, m_Handle, records.data(), count,
                    sizeof(BML_BehaviorPlanInstance), &written, &status),
                status);
            if (code != BML_OK)
                return Result<std::vector<Plan::Instance>>::Failure(
                    code, Detail::ReadStatus(status));
            if (written != records.size())
                return Result<std::vector<Plan::Instance>>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE,
                    Detail::ReadStatus(status));
        }

        std::vector<Plan::Instance> instances;
        instances.reserve(records.size());
        for (const BML_BehaviorPlanInstance &record : records) {
            const auto symbols = std::find_if(
                m_Rules.begin(), m_Rules.end(),
                [&](const Detail::PlanSymbols &rule) {
                    return rule.Binding == record.Binding;
                });
            if (record.StructSize < sizeof(record) ||
                symbols == m_Rules.end() || !record.PlanRevision ||
                !record.Binding ||
                !record.World || !record.Revision || !record.Identity ||
                !Detail::ValidObjectRef(record.Script) ||
                !record.Script.Domain) {
                return Result<std::vector<Plan::Instance>>::Failure(
                    BML_ERROR_MALFORMED_MESSAGE,
                    Detail::ReadStatus(status));
            }
            instances.push_back(Plan::Instance(
                m_Session, m_Handle, record, symbols->Edit,
                symbols->HandleLimit));
        }
        return Result<std::vector<Plan::Instance>>::Success(
            std::move(instances), Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<std::vector<Plan::Instance>>::Failure(
            BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<Plan::Instance>>::Failure(BML_ERROR_FAIL);
    }
}

template <class First, class... More>
inline Result<Behavior::Patch> Session::Apply(
    std::string_view name, First &&first, More &&...more) const {
    static_assert(
        std::is_same_v<std::decay_t<First>, Detail::PatchTarget> &&
            (std::is_same_v<std::decay_t<More>, Detail::PatchTarget> && ...),
        "Behavior Session::Apply expects On(Graph, Edit) entries.");
    std::vector<Detail::PatchTarget> targets;
    try {
        targets.reserve(1 + sizeof...(more));
        targets.push_back(std::forward<First>(first));
        (targets.push_back(std::forward<More>(more)), ...);
    } catch (const std::bad_alloc &) {
        return Result<Behavior::Patch>::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
    return Apply(name, std::move(targets));
}

template <class First, class... More,
          std::enable_if_t<
              !std::is_same_v<std::decay_t<First>, Scripts>, int>>
inline Result<Behavior::Plan> Session::Plan(
    std::string_view name, First &&first, More &&...more) const {
    static_assert(
        std::is_same_v<std::decay_t<First>, Detail::PlanRule> &&
            (std::is_same_v<std::decay_t<More>, Detail::PlanRule> && ...),
        "Behavior Session::Plan expects On(Scripts, Edit) entries.");
    std::vector<Detail::PlanRule> rules;
    try {
        rules.reserve(1 + sizeof...(more));
        rules.push_back(std::forward<First>(first));
        (rules.push_back(std::forward<More>(more)), ...);
    } catch (const std::bad_alloc &) {
        return Result<Behavior::Plan>::Failure(BML_ERROR_OUT_OF_MEMORY);
    }
    return Plan(name, std::move(rules));
}

inline Result<Patch> Graph::Apply(std::string_view name,
                                  const Edit &edit) const {
    try {
        return Session::Apply(
            m_Session, name,
            std::vector<Detail::PatchTarget>{On(*this, edit)});
    } catch (const std::bad_alloc &) {
        return Result<Patch>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Patch>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Patch> Session::Apply(
    std::string_view name, std::vector<Detail::PatchTarget> targets) const {
    return Apply(m_State, name, std::move(targets));
}

inline Result<Patch> Session::Apply(
    const std::shared_ptr<Detail::SessionState> &session,
    std::string_view name, std::vector<Detail::PatchTarget> targets) {
    if (!session || !session->Api || !session->Handle)
        return Result<Patch>::Failure(BML_ERROR_INVALID_HANDLE);
    if (name.empty() || targets.empty() ||
        !BML_IFACE_HAS(session->Api, BML_BehaviorInterfaceV2, ReplacePatch))
        return Result<Patch>::Failure(
            name.empty() || targets.empty() ? BML_ERROR_INVALID_PARAMETER
                                             : BML_ERROR_VERSION_MISMATCH);
    try {
        Result<Detail::PatchWire> compiled =
            Detail::PatchWire::Compile(session, targets, true);
        if (!compiled)
            return Result<Patch>::Failure(
                compiled.Code(), compiled.GetStatus());
        Detail::PatchWire wire = std::move(compiled).Value();

        BML_BehaviorPatchSpec spec{};
        spec.StructSize = sizeof(spec);
        spec.Name = Detail::Text(name);
        spec.Edits = wire.Targets.data();
        spec.EditCount = static_cast<std::uint32_t>(wire.Targets.size());
        BML_BehaviorPatch handle = nullptr;
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            session->Api->ApplyPatch(
                session->Handle, &spec, &handle, nullptr, &status), status);
        Patch owned(session, handle, std::move(wire.Symbols));
        if (code != BML_OK || !handle)
            return Result<Patch>::Failure(
                code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code,
                Detail::ReadStatus(status));
        return Result<Patch>::Success(std::move(owned),
                                      Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Patch>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Patch>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<Plan> Session::Plan(std::string_view name,
                                  const Scripts &scripts,
                                  const Edit &edit) const {
    return Plan(name, std::vector<Detail::PlanRule>{On(scripts, edit)});
}

inline Result<Plan> Session::Plan(
    std::string_view name, std::vector<Detail::PlanRule> rules) const {
    if (!m_State || !m_State->Api || !m_State->Handle)
        return Result<Behavior::Plan>::Failure(BML_ERROR_INVALID_HANDLE);
    if (name.empty() || rules.empty() ||
        !BML_IFACE_HAS(m_State->Api, BML_BehaviorInterfaceV2, ReplacePlan))
        return Result<Behavior::Plan>::Failure(
            name.empty() || rules.empty() ? BML_ERROR_INVALID_PARAMETER
                                          : BML_ERROR_VERSION_MISMATCH);
    try {
        Result<Detail::PlanWire> compiled =
            Detail::PlanWire::Compile(m_State, rules);
        if (!compiled)
            return Result<Behavior::Plan>::Failure(
                compiled.Code(), compiled.GetStatus());
        Detail::PlanWire wire = std::move(compiled).Value();

        BML_BehaviorPlanSpec spec{};
        spec.StructSize = sizeof(spec);
        spec.Name = Detail::Text(name);
        spec.Edits = wire.Rules.data();
        spec.EditCount = static_cast<std::uint32_t>(wire.Rules.size());

        BML_BehaviorPlan handle = nullptr;
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            m_State->Api->SubmitPlan(
                m_State->Handle, &spec, &handle, nullptr, &status),
            status);
        Behavior::Plan owned(m_State, handle, std::move(wire.Symbols));
        if (code != BML_OK || !handle) {
            return Result<Behavior::Plan>::Failure(
                code == BML_OK ? BML_ERROR_MALFORMED_MESSAGE : code,
                Detail::ReadStatus(status));
        }
        return Result<Behavior::Plan>::Success(
            std::move(owned), Detail::ReadStatus(status));
    } catch (const std::bad_alloc &) {
        return Result<Behavior::Plan>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Behavior::Plan>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<PatchInfo> Patch::SetActive(bool active) {
    if (!*this || !BML_IFACE_HAS(
            m_Session->Api, BML_BehaviorInterfaceV2, SetPatchActive))
        return Result<PatchInfo>::Failure(
            *this ? BML_ERROR_VERSION_MISMATCH : BML_ERROR_INVALID_HANDLE);
    BML_BehaviorPatchInfo wire{};
    wire.StructSize = sizeof(wire);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->SetPatchActive(
            m_Session->Handle, m_Handle, active ? 1u : 0u,
            &wire, &status), status);
    if (code != BML_OK)
        return Result<PatchInfo>::Failure(code, Detail::ReadStatus(status));
    return Detail::CompletePatchInfo(m_Session, m_Handle, wire, status);
}

inline Result<PatchInfo> Patch::Enable() { return SetActive(true); }
inline Result<PatchInfo> Patch::Disable() { return SetActive(false); }

inline Result<PatchInfo> Patch::Replace(
    std::vector<Detail::PatchTarget> targets) {
    if (!*this || targets.empty() || !BML_IFACE_HAS(
            m_Session->Api, BML_BehaviorInterfaceV2, ReplacePatch))
        return Result<PatchInfo>::Failure(
            !*this ? BML_ERROR_INVALID_HANDLE :
            targets.empty() ? BML_ERROR_INVALID_PARAMETER
                          : BML_ERROR_VERSION_MISMATCH);
    try {
        Result<Detail::PatchWire> compiled =
            Detail::PatchWire::Compile(
                m_Session, targets, false, m_NextBinding);
        if (!compiled)
            return Result<PatchInfo>::Failure(
                compiled.Code(), compiled.GetStatus());
        Detail::PatchWire program = std::move(compiled).Value();
        m_Edits.reserve(m_Edits.size() + program.Symbols.size());

        BML_BehaviorPatchInfo info{};
        info.StructSize = sizeof(info);
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            m_Session->Api->ReplacePatch(
                m_Session->Handle, m_Handle, program.Targets.data(),
                static_cast<std::uint32_t>(program.Targets.size()),
                &info, &status),
            status);
        const std::uint64_t lastBinding = program.Symbols.back().Binding;
        m_NextBinding = lastBinding == (std::numeric_limits<std::uint64_t>::max)()
            ? 0 : lastBinding + 1;
        const bool retained = code == BML_OK ||
            info.State == BML_BEHAVIOR_PATCH_PENDING ||
            info.State == BML_BEHAVIOR_PATCH_CONFLICTED;
        if (retained) {
            m_Edits.insert(
                m_Edits.end(),
                std::make_move_iterator(program.Symbols.begin()),
                std::make_move_iterator(program.Symbols.end()));
        }
        if (code != BML_OK)
            return Result<PatchInfo>::Failure(code, Detail::ReadStatus(status));
        return Detail::CompletePatchInfo(m_Session, m_Handle, info, status);
    } catch (const std::bad_alloc &) {
        return Result<PatchInfo>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<PatchInfo>::Failure(BML_ERROR_FAIL);
    }
}

inline Result<PlanInfo> Plan::SetActive(bool active) {
    if (!*this || !BML_IFACE_HAS(
            m_Session->Api, BML_BehaviorInterfaceV2, SetPlanActive))
        return Result<PlanInfo>::Failure(
            *this ? BML_ERROR_VERSION_MISMATCH : BML_ERROR_INVALID_HANDLE);
    BML_BehaviorPlanInfo wire{};
    wire.StructSize = sizeof(wire);
    BML_BehaviorStatus status = Detail::EmptyStatus();
    const int code = Detail::WireCode(
        m_Session->Api->SetPlanActive(
            m_Session->Handle, m_Handle, active ? 1u : 0u,
            &wire, &status), status);
    if (code != BML_OK)
        return Result<PlanInfo>::Failure(code, Detail::ReadStatus(status));
    return Detail::CompletePlanInfo(m_Session, m_Handle, wire, status);
}

inline Result<PlanInfo> Plan::Enable() { return SetActive(true); }
inline Result<PlanInfo> Plan::Disable() { return SetActive(false); }

inline Result<PlanInfo> Plan::Replace(
    std::vector<Detail::PlanRule> rules) {
    if (!*this || rules.empty() || !BML_IFACE_HAS(
            m_Session->Api, BML_BehaviorInterfaceV2, ReplacePlan))
        return Result<PlanInfo>::Failure(
            !*this ? BML_ERROR_INVALID_HANDLE :
            rules.empty() ? BML_ERROR_INVALID_PARAMETER
                          : BML_ERROR_VERSION_MISMATCH);
    try {
        Result<Detail::PlanWire> compiled =
            Detail::PlanWire::Compile(m_Session, rules, m_NextBinding);
        if (!compiled)
            return Result<PlanInfo>::Failure(
                compiled.Code(), compiled.GetStatus());
        Detail::PlanWire program = std::move(compiled).Value();
        m_Rules.reserve(m_Rules.size() + program.Symbols.size());

        BML_BehaviorPlanInfo info{};
        info.StructSize = sizeof(info);
        BML_BehaviorStatus status = Detail::EmptyStatus();
        const int code = Detail::WireCode(
            m_Session->Api->ReplacePlan(
                m_Session->Handle, m_Handle, program.Rules.data(),
                static_cast<std::uint32_t>(program.Rules.size()),
                &info, &status),
            status);
        const std::uint64_t lastBinding = program.Symbols.back().Binding;
        m_NextBinding = lastBinding == (std::numeric_limits<std::uint64_t>::max)()
            ? 0 : lastBinding + 1;
        const bool retained = code == BML_OK ||
            info.State == BML_BEHAVIOR_PLAN_RECONCILING ||
            info.State == BML_BEHAVIOR_PLAN_PARTIAL ||
            info.State == BML_BEHAVIOR_PLAN_CONFLICTED;
        if (retained) {
            m_Rules.insert(
                m_Rules.end(),
                std::make_move_iterator(program.Symbols.begin()),
                std::make_move_iterator(program.Symbols.end()));
        }
        if (code != BML_OK)
            return Result<PlanInfo>::Failure(code, Detail::ReadStatus(status));
        return Detail::CompletePlanInfo(m_Session, m_Handle, info, status);
    } catch (const std::bad_alloc &) {
        return Result<PlanInfo>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<PlanInfo>::Failure(BML_ERROR_FAIL);
    }
}

} // namespace BML::Behavior

#endif // BML_BEHAVIOR_DETAIL_EDIT_PROGRAM_HPP
