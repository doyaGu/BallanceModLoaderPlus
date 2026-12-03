#ifndef BML_BEHAVIOR_GRAPH_H
#define BML_BEHAVIOR_GRAPH_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "Behavior/Core/Layout.h"
#include "Behavior/Core/ObjectRef.h"
#include "Behavior/Core/Status.h"

namespace BML::Behavior::Internal {

namespace Parameter {
class Binding;
}

enum class GraphView {
    Logical,
    Live,
};

enum class Truth {
    No,
    Yes,
    Unknown,
};

struct NativeRef {
    std::uint64_t Id = 0;
    const void *Address = nullptr;

    [[nodiscard]] explicit operator bool() const noexcept {
        return Id != 0 && Address != nullptr;
    }

    friend bool operator==(const NativeRef &, const NativeRef &) = default;
};

struct GraphPort {
    SlotKind Kind = SlotKind::Input;
    std::uint64_t LayoutGeneration = 0;
    int Index = -1;
    int Occurrence = 0;
    CKGUID Type = CKGUID();
    bool Dynamic = false;
    std::string Name;
    bool Active = false;
};

// What an installed edit made of a Node. Only a Live view reports anything
// but Logical: a Logical view hides the other two.
enum class NodeRole {
    Logical,
    // Created by a Patch or Plan to realize its edit.
    Infrastructure,
    // Infrastructure an installation no longer uses but has not destroyed.
    Retired,
};

struct GraphNode {
    std::uint64_t Id = 0;
    ObjectRef Object;
    std::uint64_t Parent = 0;
    int Index = -1;
    int Occurrence = 0;
    std::uint64_t LayoutGeneration = 0;
    BehaviorKind Kind = BehaviorKind::Function;
    NodeRole Role = NodeRole::Logical;
    CKGUID Prototype = CKGUID();
    std::string Name;
    int Priority = 0;
    bool Active = false;
    std::vector<GraphPort> Ports;
};

struct GraphEndpoint {
    std::uint64_t Node = 0;
    SlotKind Kind = SlotKind::Input;
    int Index = -1;

    friend bool operator==(const GraphEndpoint &,
                           const GraphEndpoint &) = default;
};

struct GraphLink {
    std::uint64_t Id = 0;
    ObjectRef Object;
    GraphEndpoint Source;
    GraphEndpoint Target;
    int InitialDelay = 0;
    int RemainingDelay = 0;
    Truth Pending = Truth::Unknown;
    // Position in the source CKBehaviorIO adjacency list. CK2 traverses this
    // list directly when that IO activates; it is independent from the graph's
    // m_SubBehaviorLinks order. Kept after the established aggregate fields so
    // existing internal fixtures cannot silently reinterpret a Link delay.
    int SourceOrder = -1;
};

struct GraphOperation {
    std::uint64_t Id = 0;
    ObjectRef Object;
    std::uint64_t Owner = 0;
    CKGUID Function = CKGUID();
    CKGUID Result = CKGUID();
    CKGUID Input1 = CKGUID();
    CKGUID Input2 = CKGUID();
    std::string Name;
};

struct GraphModel {
    GraphView View = GraphView::Logical;
    ObjectRef Root;
    std::uint64_t Generation = 0;
    std::uint64_t Fingerprint = 0;
    std::vector<GraphNode> Nodes;
    std::vector<GraphLink> Links;
    std::vector<GraphOperation> Operations;
};

// CKEdit owns the logical identity of resources claimed by a Patch. The CK
// graph reader consumes exact native identities and endpoint facts instead of
// trying to infer Patch infrastructure from native names or graph shape.
struct GraphLinkShape {
    GraphEndpoint Source;
    GraphEndpoint Target;
    int InitialDelay = 0;

    friend bool operator==(const GraphLinkShape &,
                           const GraphLinkShape &) = default;
};

struct LogicalGraphLink {
    NativeRef Object;
    GraphLinkShape Live;
    // An absent logical shape means that this is an infrastructure Link.
    std::optional<GraphLinkShape> Logical;
};

struct LogicalGraph {
    std::vector<NativeRef> InfrastructureNodes;
    std::vector<LogicalGraphLink> Links;
};

enum class ReadMode {
    NonForcing,
};

enum class ValueState {
    Available,
    Indeterminate,
    Unsupported,
};

enum class ValueRelation {
    Stored,
    Direct,
    Shared,
    Operation,
};

using ValueData = std::variant<
    std::monostate, bool, std::int32_t, float, std::string,
    std::array<float, 2>, std::array<float, 3>, std::array<float, 4>,
    std::array<float, 6>, std::array<float, 16>, ObjectRef>;

struct GraphValue {
    ValueState State = ValueState::Unsupported;
    ValueRelation Relation = ValueRelation::Stored;
    CKGUID Type = CKGUID();
    Parameter::Form Form = Parameter::Form::Unsupported;
    ValueData Data;

    friend bool operator==(const GraphValue &, const GraphValue &) = default;
};

enum class SlotSource : std::uint32_t {
    Real = 0,
    Direct = 1,
    Shared = 2,
    Destination = 3,
};

struct LiveNodeState {
    bool Active = false;
    std::uint32_t InputCount = 0;
    std::uint32_t OutputCount = 0;
    std::uint64_t ActiveInputsMask = 0;
    std::uint64_t ActiveOutputsMask = 0;
    std::uint64_t LayoutGeneration = 0;
    bool QuerySlotActive = false;
};

struct ActivateRequest {
    std::uint64_t LayoutGeneration = 0;
    std::int32_t InputIndex = -1;
    bool ActivateNode = false;
    bool ActivateParent = false;
    bool ActivateSceneReset = false;
};

// The CK adapter owns native identity validation. A NativeRef is never
// dereferenced by the graph model itself.
class GraphSource {
public:
    virtual ~GraphSource() = default;

    virtual Status Refer(void *object, NativeRef &out) = 0;
    virtual Status Read(const NativeRef &root, GraphView view,
                        GraphModel &out) = 0;
    virtual Status ReadLayout(const NativeRef &node, Layout &out) = 0;
    virtual Status ReadValue(const NativeRef &node,
                             std::uint64_t layoutGeneration,
                             const Slot &slot,
                             ReadMode mode, GraphValue &out) = 0;
    virtual Status ReadNodeState(const NativeRef &,
                                 std::uint64_t,
                                 SlotKind,
                                 std::int32_t,
                                 LiveNodeState &) {
        return {Error::Unavailable, CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                "Live Behavior node state inspection is unavailable."};
    }
    virtual Status ActivateNode(const NativeRef &, const ActivateRequest &) {
        return {Error::Unavailable, CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                "Live Behavior node activation is unavailable."};
    }
    virtual Status ReadSlotValue(const NativeRef &,
                                 std::uint64_t,
                                 const Slot &,
                                 SlotSource,
                                 std::int32_t,
                                 GraphValue &) {
        return {Error::Unavailable, CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                "Live Behavior slot read is unavailable."};
    }
    virtual Status WriteSlotValue(const NativeRef &,
                                  std::uint64_t,
                                  const Slot &,
                                  SlotSource,
                                  std::int32_t,
                                  bool,
                                  const Parameter::Binding &) {
        return {Error::Unavailable, CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                "Live Behavior slot write is unavailable."};
    }
    virtual Status GraphFingerprint(const NativeRef &root, GraphView view,
                                    std::uint64_t &out) = 0;
    virtual Status LayoutFingerprint(const NativeRef &node,
                                     std::uint64_t &out) = 0;

    // Native identity generations and logical projections are world state.
    // The CK adapter receives deletion before IDs can be reused, then drops
    // all remaining state after the world has retired.
    virtual void ObjectsToBeDeleted(const CK_ID *, int) {}
    virtual void ResetWorld() {}

    // Graph sources that can expose CKEdit's logical view retain this state by
    // exact native identity. Other sources may keep their own logical model.
    virtual void SetLogicalGraph(const NativeRef &, LogicalGraph) {}
};

class Runtime;

[[nodiscard]] std::unique_ptr<GraphSource> MakeCKGraphSource(
    CKContext *context, Runtime &runtime,
    std::function<ObjectRef(const void *)> issueObjectRef);

} // namespace BML::Behavior::Internal

#endif // BML_BEHAVIOR_GRAPH_H
