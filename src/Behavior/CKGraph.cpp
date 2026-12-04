#include "Behavior/Graph.h"

#include "Behavior/Core/Hash.h"
#include "Behavior/Engine/Access.h"
#include "Behavior/Engine/Graph.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "Behavior/Runtime.h"

namespace BML::Behavior::Internal {
namespace {

template <typename T>
void Hash(std::uint64_t &hash, const T &value) {
    Fnv::Value(hash, value);
}

void HashText(std::uint64_t &hash, const std::string &text) {
    Fnv::Text(hash, text);
}

Status Failure(Error error, std::string message,
               Phase phase = Phase::None) {
    Status status{error, CKERR_INVALIDOBJECT, CKBR_PARAMETERERROR,
                  std::move(message)};
    status.Details.Stage = phase;
    return status;
}

class CKGraphSource final : public GraphSource {
public:
    CKGraphSource(CKContext *context, Runtime &runtime,
                  std::function<ObjectRef(const void *)> issueObjectRef)
        : m_Context(context), m_Runtime(runtime),
          m_IssueObjectRef(std::move(issueObjectRef)) {}

    Status Refer(void *object, NativeRef &out) override {
        out = {};
        CKObject *native = static_cast<CKObject *>(object);
        if (!Valid(native))
            return Failure(Error::InvalidState,
                           "The inspected Virtools object is stale.");
        out = {static_cast<std::uint64_t>(
                   static_cast<std::uint32_t>(native->GetID())), native};
        return {};
    }

    Status Read(const NativeRef &root, GraphView view,
                GraphModel &out) override {
        out = {};
        CKBehavior *graph = ResolveBehavior(root);
        if (!graph)
            return Failure(Error::InvalidState,
                           "The inspected Behavior graph is stale.");

        Status status = ReadGraph(graph, true, out);
        if (!status)
            return status;
        out.View = view;
        if (view == GraphView::Logical) {
            status = ApplyLogical(graph, out);
            if (!status)
                return status;
        } else {
            MarkRoles(graph, out);
        }

        ObjectRef rootObject;
        status = Issue(graph, rootObject);
        if (!status)
            return status;
        out.Root = rootObject;
        out.Fingerprint = Fingerprint(out);
        Generation &state = m_Generations[graph->GetID()][ViewIndex(view)];
        if (state.Address != graph || state.Fingerprint != out.Fingerprint) {
            state.Address = graph;
            state.Fingerprint = out.Fingerprint;
            if (state.Value != (std::numeric_limits<std::uint64_t>::max)())
                ++state.Value;
        }
        out.Generation = state.Value;
        return {};
    }

    Status ReadLayout(const NativeRef &node, Layout &out) override {
        CKBehavior *behavior = ResolveBehavior(node);
        if (!behavior)
            return Failure(Error::InvalidState,
                           "The inspected Behavior node is stale.");
        out = m_Runtime.Describe(behavior);
        out.Generation = TrackLayout(behavior);
        // A script graph created by an author has no prototype GUID, but its
        // boundary and data layout are still native CKBehavior state.  A
        // prototype identifies a reusable BB; it is not a prerequisite for
        // inspecting a live graph.
        return {};
    }

    Status ReadValue(const NativeRef &node,
                     std::uint64_t layoutGeneration,
                     const Slot &slot,
                     ReadMode mode, GraphValue &out) override {
        if (mode != ReadMode::NonForcing) {
            out = {};
            return Failure(Error::ObserverUnavailable,
                           "Only non-forcing Behavior value reads are portable.");
        }
        return ReadSlotValue(node, {layoutGeneration, slot, SlotSource::Real, 0}, out);
    }

    Status ReadNodeState(const NativeRef &node,
                         std::uint64_t expectedLayoutGeneration,
                         std::optional<PortQuery> query,
                         LiveNodeState &out) override {
        out = {};
        CKBehavior *behavior = ResolveBehavior(node);
        if (!behavior)
            return Failure(Error::InvalidState,
                           "The inspected Behavior node is stale.");
        if (query && expectedLayoutGeneration == 0)
            return Failure(Error::InvalidArgument,
                           "An indexed port query requires its Layout generation.");
        const std::uint64_t liveGeneration = TrackLayout(behavior);
        if (expectedLayoutGeneration && liveGeneration != expectedLayoutGeneration)
            return Failure(Error::StaleLayout,
                           "The inspected node belongs to an older Behavior Layout.");

        const int inputCount = (std::max)(0, behavior->GetInputCount());
        const int outputCount = (std::max)(0, behavior->GetOutputCount());
        bool queryActive = false;
        if (query) {
            if (query->Kind == SlotKind::Input) {
                if (query->Index < 0 || query->Index >= inputCount)
                    return Failure(Error::SlotNotFound,
                                   "Behavior input IO index is out of range.");
                queryActive = behavior->IsInputActive(query->Index) != FALSE;
            } else if (query->Kind == SlotKind::Output) {
                if (query->Index < 0 || query->Index >= outputCount)
                    return Failure(Error::SlotNotFound,
                                   "Behavior output IO index is out of range.");
                queryActive = behavior->IsOutputActive(query->Index) != FALSE;
            } else {
                return Failure(Error::SlotNotFound,
                               "ReadNodeState port queries apply only to Behavior In or Out slots.");
            }
        }

        out.Active = behavior->IsActive() != FALSE;
        out.InputCount = static_cast<std::uint32_t>(inputCount);
        out.OutputCount = static_cast<std::uint32_t>(outputCount);
        out.LayoutGeneration = liveGeneration;
        out.QuerySlotActive = queryActive;
        const int inputMaskLimit = (std::min)(inputCount, 64);
        for (int i = 0; i < inputMaskLimit; ++i) {
            if (behavior->IsInputActive(i) != FALSE)
                out.ActiveInputsMask |= (std::uint64_t{1} << i);
        }
        const int outputMaskLimit = (std::min)(outputCount, 64);
        for (int i = 0; i < outputMaskLimit; ++i) {
            if (behavior->IsOutputActive(i) != FALSE)
                out.ActiveOutputsMask |= (std::uint64_t{1} << i);
        }
        return {};
    }

    Status ActivateNode(const NativeRef &node,
                        const ActivateRequest &request) override {
        if (!request.ActivateNode && !request.ActivateParent &&
            !request.ActivateSceneReset && request.InputIndex < 0) {
            return Failure(Error::InvalidState,
                           "ActivateNode requires at least one activation flag or input index.");
        }
        CKBehavior *behavior = ResolveBehavior(node);
        if (!behavior)
            return Failure(Error::InvalidState,
                           "The target Behavior node is stale.");
        if (request.LayoutGeneration &&
            TrackLayout(behavior) != request.LayoutGeneration) {
            return Failure(Error::StaleLayout,
                           "The target node belongs to an older Behavior Layout.");
        }
        if (request.InputIndex >= 0) {
            const int inputCount = (std::max)(0, behavior->GetInputCount());
            if (request.InputIndex >= inputCount) {
                return Failure(Error::SlotNotFound,
                               "Behavior input IO index is out of range.");
            }
        }
        CKBehavior *parent = nullptr;
        if (request.ActivateParent) {
            parent = behavior->GetParent();
            if (!parent || !Valid(parent)) {
                return Failure(Error::InvalidState,
                               "Behavior node has no live enclosing parent graph.");
            }
        }
        CKScene *scene = nullptr;
        if (request.ActivateSceneReset) {
            if ((behavior->GetType() & CKBEHAVIORTYPE_SCRIPT) == 0) {
                return Failure(Error::InvalidState,
                               "Scene reset activation requires a Behavior script.");
            }
            scene = m_Context ? m_Context->GetCurrentScene() : nullptr;
            if (!scene) {
                return Failure(Error::Unavailable,
                               "No current Virtools scene is available.");
            }
        }

        // Activate enclosing parent before node, and node before input IO:
        // in CK2, CKBehavior::Activate(TRUE) invokes Reset() whenever the
        // behavior's flags are 0, which clears active bits on sub-behaviors
        // and input IOs if called afterwards.
        if (request.ActivateParent && parent)
            parent->Activate(TRUE);
        if (request.ActivateNode)
            behavior->Activate(TRUE);
        if (request.InputIndex >= 0)
            behavior->ActivateInput(request.InputIndex, TRUE);
        if (request.ActivateSceneReset && scene)
            scene->Activate(behavior, TRUE);
        return {};
    }

    Status ReadSlotValue(const NativeRef &node,
                         const SlotTarget &target,
                         GraphValue &out) override {
        out = {};
        CKParameter *parameter = nullptr;
        ValueRelation relation = ValueRelation::Stored;
        Status status = ResolveSlotParameter(
            node, target, false, parameter, relation);
        if (!status)
            return status;
        out.Relation = relation;
        if (!parameter) {
            out.State = ValueState::Indeterminate;
            return {};
        }
        if (CKParameterOperation::Cast(parameter->GetOwner())) {
            out.State = ValueState::Indeterminate;
            out.Relation = ValueRelation::Operation;
            out.Type = parameter->GetGUID();
            return {};
        }

        const Parameter::Type type = Parameter::Describe(
            m_Context ? m_Context->GetParameterManager() : nullptr,
            parameter->GetGUID());
        out.Type = type.Guid;
        out.Form = type.ValueForm;
        if (!type.Valid || !type.Supported()) {
            out.State = ValueState::Unsupported;
            return {};
        }
        out.State = ValueState::Available;
        return ReadParameter(parameter, type, out);
    }

    Status WriteSlotValue(const NativeRef &node,
                          const SlotTarget &target,
                          bool propagate,
                          const Parameter::Binding &value) override {
        CKParameter *parameter = nullptr;
        ValueRelation relation = ValueRelation::Stored;
        Status status = ResolveSlotParameter(
            node, target, true, parameter, relation);
        if (!status)
            return status;
        if (!parameter) {
            return Failure(Error::SourceInvalid,
                           "The addressed Behavior slot has no writable parameter.");
        }
        if (CKParameterOperation::Cast(parameter->GetOwner())) {
            return Failure(Error::SourceConflict,
                           "A CKParameterOperation output cannot be overwritten directly.");
        }
        return WriteLiveParameter(parameter, value, propagate);
    }

    Status GraphFingerprint(const NativeRef &root, GraphView view,
                            std::uint64_t &out) override {
        CKBehavior *graph = ResolveBehavior(root);
        if (!graph)
            return Failure(Error::InvalidState,
                           "The watched Behavior graph is stale.");
        Status status = ReadGraph(graph, false, m_FingerprintModel);
        if (status && view == GraphView::Logical)
            status = ApplyLogical(graph, m_FingerprintModel);
        if (status)
            out = Fingerprint(m_FingerprintModel);
        return status;
    }

    void SetLogicalGraph(const NativeRef &root,
                         LogicalGraph graph) override {
        if (!root)
            return;
        LogicalState &state = m_Logical[root.Id];
        if (state.Root != root)
            state = {};
        state.Root = root;

        const auto currentNode = [&](const NativeRef &node) {
            return std::find(graph.InfrastructureNodes.begin(),
                             graph.InfrastructureNodes.end(), node) !=
                   graph.InfrastructureNodes.end();
        };
        for (const NativeRef &node : state.Graph.InfrastructureNodes) {
            if (!currentNode(node) &&
                std::find(state.RetiredNodes.begin(), state.RetiredNodes.end(),
                          node) == state.RetiredNodes.end())
                state.RetiredNodes.push_back(node);
        }
        const auto currentLink = [&](const NativeRef &link) {
            return std::any_of(graph.Links.begin(), graph.Links.end(),
                               [&](const LogicalGraphLink &candidate) {
                                   return candidate.Object == link;
                               });
        };
        for (const LogicalGraphLink &link : state.Graph.Links) {
            if (!link.Logical && !currentLink(link.Object) &&
                std::find(state.RetiredLinks.begin(), state.RetiredLinks.end(),
                          link.Object) == state.RetiredLinks.end())
                state.RetiredLinks.push_back(link.Object);
        }
        state.Graph = std::move(graph);
        std::erase_if(state.RetiredNodes, currentNode);
        std::erase_if(state.RetiredLinks, currentLink);
        if (state.Graph.InfrastructureNodes.empty() &&
            state.Graph.Links.empty() && state.RetiredNodes.empty() &&
            state.RetiredLinks.empty()) {
            m_Logical.erase(root.Id);
        }
    }

    void ObjectsToBeDeleted(const CK_ID *ids, int count) override {
        if (!ids || count <= 0)
            return;
        for (int index = 0; index < count; ++index) {
            const CK_ID id = ids[index];
            // CK2 reuses a freed CK_ID at once and a new object may take the
            // freed address. The generation is kept without its address, so
            // the next object under this ID starts one past it and no Layout
            // read from the deleted object passes as current.
            if (const auto state = m_Generations.find(id);
                state != m_Generations.end()) {
                for (Generation &view : state->second)
                    view.Address = nullptr;
            }
            if (const auto state = m_LayoutGenerations.find(id);
                state != m_LayoutGenerations.end()) {
                state->second.Address = nullptr;
            }
            m_Logical.erase(static_cast<std::uint32_t>(id));
        }

        const auto deleting = [&](const NativeRef &item) {
            return std::find(ids, ids + count, static_cast<CK_ID>(item.Id)) !=
                ids + count;
        };
        for (auto state = m_Logical.begin(); state != m_Logical.end();) {
            // Destruction can run before CKEdit publishes the reduced
            // projection. Remove each object from both the current and retired
            // sets now, or that later publication can retire a dead identity
            // and hide a new CK object that reuses its slot.
            std::erase_if(state->second.Graph.InfrastructureNodes, deleting);
            std::erase_if(state->second.Graph.Links,
                          [&](const LogicalGraphLink &item) {
                              return deleting(item.Object);
                          });
            std::erase_if(state->second.RetiredNodes, deleting);
            std::erase_if(state->second.RetiredLinks, deleting);
            if (state->second.Graph.InfrastructureNodes.empty() &&
                state->second.Graph.Links.empty() &&
                state->second.RetiredNodes.empty() &&
                state->second.RetiredLinks.empty()) {
                state = m_Logical.erase(state);
            } else {
                ++state;
            }
        }
    }

    void ResetWorld() override {
        m_Generations = {};
        m_LayoutGenerations = {};
        m_Logical = {};
        m_FingerprintModel = {};
        m_LinksBySource = {};
        m_OperationsById = {};
        m_HiddenNodes = {};
        m_SourceOrder = {};
    }

    Status LayoutFingerprint(const NativeRef &node,
                             std::uint64_t &out) override {
        CKBehavior *behavior = ResolveBehavior(node);
        if (!behavior)
            return Failure(Error::InvalidState,
                           "The watched Behavior node is stale.");
        out = TrackLayout(behavior);
        return {};
    }

private:
    Status FingerprintLayout(CKBehavior *behavior,
                             std::uint64_t &out) const {
        out = LayoutIdentity(behavior);
        return {};
    }

    std::uint64_t TrackLayout(CKBehavior *behavior) const {
        std::uint64_t fingerprint = 0;
        if (!FingerprintLayout(behavior, fingerprint))
            return 0;
        // Runtime generations also change at lifecycle callback boundaries,
        // including a layout that changes and returns to the same shape before
        // it can be observed. The native fingerprint additionally covers graph
        // edits and provider changes outside Runtime ownership.
        Hash(fingerprint, m_Runtime.LayoutGeneration(behavior));
        Generation &state = m_LayoutGenerations[behavior->GetID()];
        if (state.Address != behavior || state.Fingerprint != fingerprint) {
            state.Address = behavior;
            state.Fingerprint = fingerprint;
            if (state.Value != (std::numeric_limits<std::uint64_t>::max)())
                ++state.Value;
        }
        return state.Value;
    }

    struct LogicalState {
        NativeRef Root;
        LogicalGraph Graph;
        std::vector<NativeRef> RetiredNodes;
        std::vector<NativeRef> RetiredLinks;
    };

    struct Generation {
        const void *Address = nullptr;
        std::uint64_t Fingerprint = 0;
        std::uint64_t Value = 0;
    };

    static std::size_t ViewIndex(GraphView view) noexcept {
        return view == GraphView::Logical ? 0u : 1u;
    }

    bool Valid(CKObject *object) const {
        return m_Context && object && object->GetCKContext() == m_Context &&
            !object->IsToBeDeleted() &&
            m_Context->GetObject(object->GetID()) == object;
    }

    CKBehavior *ResolveBehavior(const NativeRef &reference) const {
        if (!m_Context || !reference)
            return nullptr;
        CKObject *object = m_Context->GetObject(
            static_cast<CK_ID>(reference.Id));
        if (object != reference.Address || !Valid(object) ||
            !CKIsChildClassOf(object, CKCID_BEHAVIOR))
            return nullptr;
        return static_cast<CKBehavior *>(object);
    }

    Status Issue(CKObject *object, ObjectRef &out) const {
        out = {};
        if (!object)
            return {};
        if (!m_IssueObjectRef)
            return Failure(Error::Unavailable,
                           "Behavior graph ObjectRefs are unavailable.");
        out = m_IssueObjectRef(object);
        return !out.IsNull()
            ? Status{} : Failure(Error::Unavailable,
                                 "A live Behavior graph object could not be referenced.");
    }

    CKGUID Prototype(CKBehavior *behavior) const {
        if (!behavior)
            return CKGUID();
        CKBehaviorPrototype *prototype = behavior->GetPrototype();
        return prototype ? prototype->GetGuid() : CKGUID();
    }

    Status AddNode(CKBehavior *behavior, CKBehavior *parent, int index,
                   bool references, bool ports, GraphModel &out) const {
        GraphNode node;
        node.Id = static_cast<std::uint64_t>(
            static_cast<std::uint32_t>(behavior->GetID()));
        if (references) {
            Status status = Issue(behavior, node.Object);
            if (!status)
                return status;
        }
        node.Parent = parent ? static_cast<std::uint64_t>(
            static_cast<std::uint32_t>(parent->GetID())) : 0;
        node.Index = index;
        node.LayoutGeneration = TrackLayout(behavior);
        node.Prototype = Prototype(behavior);
        node.Name = behavior->GetName() ? behavior->GetName() : "";
        node.Occurrence = static_cast<int>(std::count_if(
            out.Nodes.begin(), out.Nodes.end(), [&](const GraphNode &existing) {
                return existing.Parent == node.Parent &&
                    existing.Name == node.Name;
            }));
        node.Priority = behavior->GetPriority();
        node.Active = behavior->IsActive() != FALSE;
        const Layout layout = m_Runtime.Describe(
            behavior, node.LayoutGeneration);
        node.Kind = layout.Kind;
        if (ports) {
            node.Ports.reserve(layout.Slots.size());
            for (const SlotInfo &slot : layout.Slots) {
                GraphPort port;
                port.Kind = slot.Kind;
                port.LayoutGeneration = node.LayoutGeneration;
                port.Index = slot.Index;
                port.Occurrence = slot.Occurrence;
                port.Type = slot.Type;
                port.Dynamic = slot.Dynamic;
                port.Name = slot.Name;
                if (slot.Kind == SlotKind::Input) {
                    CKBehaviorIO *io = behavior->GetInput(slot.Index);
                    port.Active = io && io->IsActive();
                } else if (slot.Kind == SlotKind::Output) {
                    CKBehaviorIO *io = behavior->GetOutput(slot.Index);
                    port.Active = io && io->IsActive();
                }
                node.Ports.push_back(std::move(port));
            }
        }
        out.Nodes.push_back(std::move(node));
        return {};
    }

    Status ReadGraph(CKBehavior *graph, bool references,
                     GraphModel &out, bool ports = true) const {
        out.View = GraphView::Logical;
        out.Root = {};
        out.Generation = 0;
        out.Fingerprint = 0;
        out.Nodes.clear();
        out.Links.clear();
        out.Operations.clear();
        out.Nodes.reserve(static_cast<std::size_t>(
            graph->GetSubBehaviorCount()) + 1u);
        Status status = AddNode(graph, nullptr, -1, references, ports, out);
        if (!status)
            return status;
        for (int index = 0; index < graph->GetSubBehaviorCount(); ++index) {
            CKBehavior *child = graph->GetSubBehavior(index);
            if (!Valid(child))
                return Failure(Error::InvalidState,
                               "A graph node disappeared during inspection.");
            status = AddNode(child, graph, index, references, ports, out);
            if (!status)
                return status;
        }

        out.Operations.reserve(static_cast<std::size_t>(
            graph->GetParameterOperationCount()));
        for (int index = 0; index < graph->GetParameterOperationCount(); ++index) {
            CKParameterOperation *operation = graph->GetParameterOperation(index);
            if (!Valid(operation) || operation->GetOwner() != graph)
                return Failure(Error::InvalidState,
                               "A graph Parameter Operation disappeared during inspection.");
            CKParameterOut *result = operation->GetOutParameter();
            if (!Valid(result))
                return Failure(Error::InvalidState,
                               "A graph Parameter Operation has no result parameter.");
            GraphOperation record;
            record.Id = static_cast<std::uint64_t>(
                static_cast<std::uint32_t>(operation->GetID()));
            if (references) {
                status = Issue(operation, record.Object);
                if (!status)
                    return status;
            }
            record.Owner = static_cast<std::uint64_t>(
                static_cast<std::uint32_t>(graph->GetID()));
            record.Function = operation->GetOperationGuid();
            record.Result = result->GetGUID();
            CKParameterIn *input1 = operation->GetInParameter1();
            CKParameterIn *input2 = operation->GetInParameter2();
            record.Input1 = Valid(input1) ? input1->GetGUID() : CKPGUID_NONE;
            record.Input2 = Valid(input2) ? input2->GetGUID() : CKPGUID_NONE;
            record.Name = operation->GetName() ? operation->GetName() : "";
            out.Operations.push_back(std::move(record));
        }

        out.Links.reserve(static_cast<std::size_t>(
            graph->GetSubBehaviorLinkCount()));
        std::unordered_set<CKBehaviorLink *> graphLinks;
        graphLinks.reserve(static_cast<std::size_t>(
            graph->GetSubBehaviorLinkCount()));
        for (int index = 0; index < graph->GetSubBehaviorLinkCount(); ++index) {
            CKBehaviorLink *link = graph->GetSubBehaviorLink(index);
            if (!Valid(link) || !graphLinks.insert(link).second)
                return Failure(Error::InvalidGraphLocality,
                               "A graph contains an invalid or repeated Link.");
        }
        m_SourceOrder.clear();
        m_SourceOrder.reserve(static_cast<std::size_t>(
            graph->GetSubBehaviorLinkCount()));
        for (int index = 0; index < graph->GetSubBehaviorLinkCount(); ++index) {
            CKBehaviorLink *link = graph->GetSubBehaviorLink(index);
            if (!Valid(link))
                return Failure(Error::InvalidState,
                               "A graph Link disappeared during inspection.");
            CKBehaviorIO *sourceIo = link->GetInBehaviorIO();
            CKBehaviorIO *targetIo = link->GetOutBehaviorIO();
            CKBehavior *source = sourceIo ? sourceIo->GetOwner() : nullptr;
            CKBehavior *target = targetIo ? targetIo->GetOwner() : nullptr;
            if (!Valid(source) || !Valid(target))
                return Failure(Error::InvalidState,
                               "A graph Link has a missing endpoint.");
            GraphLink record;
            record.Id = static_cast<std::uint64_t>(
                static_cast<std::uint32_t>(link->GetID()));
            if (references) {
                status = Issue(link, record.Object);
                if (!status)
                    return status;
            }
            record.Source.Node = static_cast<std::uint64_t>(
                static_cast<std::uint32_t>(source->GetID()));
            record.Source.Index = source->GetOutputPosition(sourceIo);
            record.Source.Kind = SlotKind::Output;
            if (record.Source.Index < 0) {
                record.Source.Index = source->GetInputPosition(sourceIo);
                record.Source.Kind = SlotKind::Input;
            }
            record.Target.Node = static_cast<std::uint64_t>(
                static_cast<std::uint32_t>(target->GetID()));
            record.Target.Index = target->GetInputPosition(targetIo);
            record.Target.Kind = SlotKind::Input;
            if (record.Target.Index < 0) {
                record.Target.Index = target->GetOutputPosition(targetIo);
                record.Target.Kind = SlotKind::Output;
            }
            if (record.Source.Index < 0 || record.Target.Index < 0)
                return Failure(Error::InvalidState,
                               "A graph Link endpoint is not owned by its Behavior.");
            auto sourceOrder = m_SourceOrder.find(link);
            if (sourceOrder == m_SourceOrder.end()) {
                {
#if BML_RUNTIME_SDL
                    const int outgoingCount = sourceIo->GetLinkCount();
#else
                    const auto *outgoing = Engine::Outgoing(sourceIo);
                    const int outgoingCount = outgoing ? outgoing->Size() : 0;
#endif
                    for (int linkIndex = 0; linkIndex < outgoingCount; ++linkIndex) {
#if BML_RUNTIME_SDL
                        CKBehaviorLink *outgoingLink = sourceIo->GetLink(linkIndex);
#else
                        auto *outgoingLink = static_cast<CKBehaviorLink *>((*outgoing)[linkIndex]);
#endif
                        if (!Valid(outgoingLink) ||
                            !graphLinks.contains(outgoingLink)) {
                            return Failure(
                                Error::InvalidGraphLocality,
                                "A source Behavior IO reaches a Link owned by another graph.");
                        }
                        m_SourceOrder.emplace(outgoingLink, linkIndex);
                    }
                }
                sourceOrder = m_SourceOrder.find(link);
            }
            if (sourceOrder == m_SourceOrder.end())
                return Failure(
                    Error::InvalidState,
                    "A graph Link is absent from its source Behavior IO order.");
            record.SourceOrder = sourceOrder->second;
            record.InitialDelay = link->GetInitialActivationDelay();
            record.RemainingDelay = link->GetActivationDelay();
            // CK2.1 exposes the residual counter but not delayed-list
            // membership. Residual delay alone cannot prove pending state.
            record.Pending = Truth::Unknown;
            out.Links.push_back(std::move(record));
        }
        return {};
    }

    bool InGraph(CKBehavior *graph, const NativeRef &reference,
                 CK_CLASSID type) const {
        if (!graph || !reference ||
            reference.Id > static_cast<std::uint64_t>(
                (std::numeric_limits<CK_ID>::max)()))
            return false;
        CKObject *object = m_Context->GetObject(static_cast<CK_ID>(reference.Id));
        if (object != reference.Address || !Valid(object) ||
            !CKIsChildClassOf(object, type))
            return false;
        if (type == CKCID_BEHAVIOR)
            return Engine::Contains(graph, static_cast<CKBehavior *>(object));
        return Engine::Contains(graph, static_cast<CKBehaviorLink *>(object));
    }

    static GraphLinkShape Shape(const GraphLink &link) {
        return {link.Source, link.Target, link.InitialDelay};
    }

    // Roles are view data: the fingerprint leaves them out, so marking a
    // Live view does not change its generation.
    void MarkRoles(CKBehavior *graph, GraphModel &model) const {
        const auto found = m_Logical.find(static_cast<std::uint32_t>(
            graph->GetID()));
        if (found == m_Logical.end() || found->second.Root.Address != graph)
            return;
        const LogicalState &state = found->second;
        const auto listed = [](const std::vector<NativeRef> &nodes,
                               std::uint64_t id) {
            return std::any_of(nodes.begin(), nodes.end(),
                               [&](const NativeRef &node) {
                                   return node.Id == id;
                               });
        };
        for (GraphNode &node : model.Nodes) {
            if (listed(state.Graph.InfrastructureNodes, node.Id))
                node.Role = NodeRole::Infrastructure;
            else if (listed(state.RetiredNodes, node.Id))
                node.Role = NodeRole::Retired;
        }
    }

    Status ApplyLogical(CKBehavior *graph, GraphModel &model) {
        const auto found = m_Logical.find(static_cast<std::uint32_t>(
            graph->GetID()));
        if (found == m_Logical.end())
            return {};
        LogicalState &state = found->second;
        if (state.Root.Address != graph) {
            m_Logical.erase(found);
            return {};
        }

        std::erase_if(state.RetiredNodes, [&](const NativeRef &node) {
            return !InGraph(graph, node, CKCID_BEHAVIOR);
        });
        std::erase_if(state.RetiredLinks, [&](const NativeRef &link) {
            return !InGraph(graph, link, CKCID_BEHAVIORLINK);
        });
        if (state.Graph.InfrastructureNodes.empty() &&
            state.Graph.Links.empty() && state.RetiredNodes.empty() &&
            state.RetiredLinks.empty()) {
            m_Logical.erase(found);
            return {};
        }
        for (const NativeRef &node : state.Graph.InfrastructureNodes) {
            if (!InGraph(graph, node, CKCID_BEHAVIOR))
                return Failure(Error::GraphChanged,
                               "A Patch infrastructure node disappeared.");
        }

        for (const LogicalGraphLink &logical : state.Graph.Links) {
            if (!InGraph(graph, logical.Object, CKCID_BEHAVIORLINK))
                return Failure(Error::GraphChanged,
                               "A Patch-controlled Link disappeared.");
            const auto link = std::find_if(
                model.Links.begin(), model.Links.end(),
                [&](const GraphLink &candidate) {
                    return candidate.Id == logical.Object.Id;
                });
            if (link == model.Links.end() || Shape(*link) != logical.Live)
                return Failure(Error::GraphChanged,
                               "A Patch-controlled Link changed outside its Patch.");
            if (logical.Logical) {
                link->Source = logical.Logical->Source;
                link->Target = logical.Logical->Target;
                link->InitialDelay = logical.Logical->InitialDelay;
            } else {
                model.Links.erase(link);
            }
        }
        for (const NativeRef &retired : state.RetiredLinks) {
            std::erase_if(model.Links, [&](const GraphLink &link) {
                return link.Id == retired.Id;
            });
        }

        std::vector<std::uint64_t> &hidden = m_HiddenNodes;
        hidden.clear();
        hidden.reserve(state.Graph.InfrastructureNodes.size() +
                       state.RetiredNodes.size());
        for (const NativeRef &node : state.Graph.InfrastructureNodes)
            hidden.push_back(node.Id);
        for (const NativeRef &node : state.RetiredNodes)
            hidden.push_back(node.Id);
        for (const GraphLink &link : model.Links) {
            if (std::find(hidden.begin(), hidden.end(), link.Source.Node) !=
                    hidden.end() ||
                std::find(hidden.begin(), hidden.end(), link.Target.Node) !=
                    hidden.end()) {
                return Failure(Error::GraphChanged,
                               "A Patch infrastructure node gained an unmanaged Link.");
            }
        }
        std::erase_if(model.Nodes, [&](const GraphNode &node) {
            return std::find(hidden.begin(), hidden.end(), node.Id) != hidden.end();
        });

        // Index and same-name occurrence belong to the view, not to hidden
        // Patch infrastructure. Keep Logical At(index) dense and make its
        // name selectors describe exactly the Nodes an author can see.
        int index = 0;
        std::unordered_map<std::string, int> occurrences;
        for (GraphNode &node : model.Nodes) {
            if (node.Parent == 0)
                continue;
            node.Index = index++;
            node.Occurrence = occurrences[node.Name]++;
        }
        return {};
    }

    std::uint64_t Fingerprint(const GraphModel &graph) {
        std::uint64_t out = Fnv::Offset;
        const auto root = std::find_if(
            graph.Nodes.begin(), graph.Nodes.end(),
            [](const GraphNode &node) { return node.Parent == 0; });
        Hash(out, root == graph.Nodes.end() ? std::uint64_t{0} : root->Id);
        const std::size_t childCount = static_cast<std::size_t>(std::count_if(
            graph.Nodes.begin(), graph.Nodes.end(),
            [](const GraphNode &node) { return node.Parent != 0; }));
        Hash(out, childCount);
        Hash(out, graph.Links.size());
        Hash(out, graph.Operations.size());

        // CK2 schedules equal-priority children in this order. The sequence
        // itself is sufficient: Index and Occurrence are derived view data
        // and, in Logical view, exclude hidden Patch infrastructure.
        for (const GraphNode &node : graph.Nodes) {
            Hash(out, node.Id);
            Hash(out, node.Parent);
            Hash(out, node.Kind);
            Hash(out, node.Prototype.d1);
            Hash(out, node.Prototype.d2);
            HashText(out, node.Name);
            Hash(out, node.Priority);
            // A logical fingerprint describes the current graph, not the
            // history of mutations that produced it. LayoutGeneration is a
            // monotonic invalidation counter, so including it would make a
            // graph differ from an identical graph after a Patch is restored.
            // Hash the reflected public layout itself instead.
            Hash(out, node.Ports.size());
            for (const GraphPort &port : node.Ports) {
                Hash(out, port.Kind);
                Hash(out, port.Index);
                Hash(out, port.Occurrence);
                Hash(out, port.Type.d1);
                Hash(out, port.Type.d2);
                Hash(out, port.Dynamic);
                HashText(out, port.Name);
            }
        }
        // m_SubBehaviorLinks only feeds CK2's activation flags, so its order
        // is not graph state. Hash the Links by identity, then hash the
        // order each source IO fires them in.
        m_LinksBySource.clear();
        m_LinksBySource.reserve(graph.Links.size());
        for (const GraphLink &link : graph.Links)
            m_LinksBySource.push_back(&link);
        std::sort(m_LinksBySource.begin(), m_LinksBySource.end(),
                  [](const GraphLink *left, const GraphLink *right) {
                      return left->Id < right->Id;
                  });
        for (const GraphLink *link : m_LinksBySource) {
            Hash(out, link->Id);
            Hash(out, link->Source.Node);
            Hash(out, link->Source.Kind);
            Hash(out, link->Source.Index);
            Hash(out, link->Target.Node);
            Hash(out, link->Target.Kind);
            Hash(out, link->Target.Index);
            Hash(out, link->InitialDelay);
        }

        std::sort(
            m_LinksBySource.begin(), m_LinksBySource.end(),
            [](const GraphLink *left, const GraphLink *right) {
                if (left->Source.Node != right->Source.Node)
                    return left->Source.Node < right->Source.Node;
                if (left->Source.Kind != right->Source.Kind)
                    return left->Source.Kind < right->Source.Kind;
                if (left->Source.Index != right->Source.Index)
                    return left->Source.Index < right->Source.Index;
                if (left->SourceOrder != right->SourceOrder)
                    return left->SourceOrder < right->SourceOrder;
                return left->Id < right->Id;
            });
        Hash(out, m_LinksBySource.size());
        for (const GraphLink *link : m_LinksBySource) {
            Hash(out, link->Source.Node);
            Hash(out, link->Source.Kind);
            Hash(out, link->Source.Index);
            Hash(out, link->Id);
        }
        m_LinksBySource.clear();

        m_OperationsById.clear();
        m_OperationsById.reserve(graph.Operations.size());
        for (const GraphOperation &operation : graph.Operations)
            m_OperationsById.push_back(&operation);
        std::sort(m_OperationsById.begin(), m_OperationsById.end(),
                  [](const GraphOperation *left,
                     const GraphOperation *right) {
                      return left->Id < right->Id;
                  });
        for (const GraphOperation *item : m_OperationsById) {
            const GraphOperation &operation = *item;
            Hash(out, operation.Id);
            Hash(out, operation.Owner);
            Hash(out, operation.Function.d1);
            Hash(out, operation.Function.d2);
            Hash(out, operation.Result.d1);
            Hash(out, operation.Result.d2);
            Hash(out, operation.Input1.d1);
            Hash(out, operation.Input1.d2);
            Hash(out, operation.Input2.d1);
            Hash(out, operation.Input2.d2);
            HashText(out, operation.Name);
        }
        m_OperationsById.clear();
        return out;
    }

    Status ReadParameter(CKParameter *parameter, const Parameter::Type &type,
                         GraphValue &out) const {
        if (type.ValueForm == Parameter::Form::Utf8) {
            const int size = parameter->GetStringValue(nullptr, FALSE);
            if (size < 0)
                return Failure(Error::PoutUnavailable,
                               "The Behavior string value could not be read.");
            std::vector<char> text(static_cast<std::size_t>(size) + 1u, '\0');
            if (size && parameter->GetStringValue(text.data(), FALSE) < 0)
                return Failure(Error::PoutUnavailable,
                               "The Behavior string value changed while it was read.");
            out.Data = std::string(text.data());
            return {};
        }
        if (type.ValueForm == Parameter::Form::Object) {
            CKObject *object = parameter->GetValueObject(FALSE);
            ObjectRef reference;
            Status status = Issue(object, reference);
            if (!status)
                return status;
            out.Data = reference;
            return {};
        }

        std::array<std::byte, sizeof(VxMatrix)> bytes{};
        if (type.Size < 0 || static_cast<std::size_t>(type.Size) > bytes.size() ||
            parameter->GetDataSize() != type.Size ||
            parameter->GetValue(bytes.data(), FALSE) != CK_OK)
            return Failure(Error::PoutUnavailable,
                           "The Behavior parameter value could not be read.");
        switch (type.ValueForm) {
        case Parameter::Form::Bool: {
            CKBOOL value = FALSE;
            std::memcpy(&value, bytes.data(), sizeof(value));
            out.Data = value != FALSE;
            break;
        }
        case Parameter::Form::Int32: {
            std::int32_t value = 0;
            std::memcpy(&value, bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        case Parameter::Form::Float32: {
            float value = 0;
            std::memcpy(&value, bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        case Parameter::Form::Vec2: {
            std::array<float, 2> value{};
            std::memcpy(value.data(), bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        case Parameter::Form::Vec3:
        case Parameter::Form::Euler: {
            std::array<float, 3> value{};
            std::memcpy(value.data(), bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        case Parameter::Form::Quaternion:
        case Parameter::Form::Rect:
        case Parameter::Form::Color: {
            std::array<float, 4> value{};
            std::memcpy(value.data(), bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        case Parameter::Form::Box: {
            std::array<float, 6> value{};
            std::memcpy(value.data(), bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        case Parameter::Form::Mat4: {
            std::array<float, 16> value{};
            std::memcpy(value.data(), bytes.data(), sizeof(value));
            out.Data = value;
            break;
        }
        default:
            out.State = ValueState::Unsupported;
            out.Data = std::monostate{};
            break;
        }
        return {};
    }

    Status ResolveSlotParameter(const NativeRef &node,
                                const SlotTarget &target,
                                bool requireWritable,
                                CKParameter *&outParameter,
                                ValueRelation &outRelation) {
        outParameter = nullptr;
        outRelation = ValueRelation::Stored;
        CKBehavior *behavior = ResolveBehavior(node);
        if (!behavior)
            return Failure(Error::InvalidState,
                           "The inspected Behavior node is stale.");
        if (target.LayoutGeneration && TrackLayout(behavior) != target.LayoutGeneration)
            return Failure(Error::StaleLayout,
                           "The inspected port belongs to an older Behavior Layout.");

        SlotInfo resolved;
        Status status = m_Runtime.Resolve(behavior, target.Selector, resolved);
        if (!status)
            return status;

        switch (resolved.Kind) {
        case SlotKind::InputParameter:
        case SlotKind::Target: {
            if (target.Source == SlotSource::Destination) {
                return Failure(Error::InvalidState,
                               "Destination resolution applies only to Behavior Pout slots.");
            }
            CKParameterIn *input = resolved.Kind == SlotKind::Target
                ? behavior->GetTargetParameter()
                : behavior->GetInputParameter(resolved.NativeIndex);
            if (!input) {
                if (requireWritable) {
                    return Failure(Error::SlotNotFound,
                                   "The addressed Behavior Pin or Target does not exist.");
                }
                return {};
            }
            if (target.Source == SlotSource::Direct) {
                outRelation = ValueRelation::Direct;
                outParameter = input->GetDirectSource();
            } else if (target.Source == SlotSource::Shared) {
                outRelation = ValueRelation::Shared;
                CKParameterIn *shared = input->GetSharedSource();
                outParameter = shared ? shared->GetRealSource() : nullptr;
            } else {
                if (input->GetSharedSource())
                    outRelation = ValueRelation::Shared;
                else if (input->GetDirectSource())
                    outRelation = ValueRelation::Direct;
                outParameter = input->GetRealSource();
            }
            return {};
        }
        case SlotKind::OutputParameter: {
            if (target.Source != SlotSource::Real &&
                target.Source != SlotSource::Destination) {
                return Failure(Error::InvalidState,
                               "Behavior Pout slots support only Real or Destination resolution.");
            }
            CKParameterOut *output = behavior->GetOutputParameter(resolved.NativeIndex);
            if (!output) {
                if (requireWritable) {
                    return Failure(Error::SlotNotFound,
                                   "The addressed Behavior Pout does not exist.");
                }
                return {};
            }
            if (target.Source == SlotSource::Destination) {
                const int destCount = (std::max)(0, output->GetDestinationCount());
                if (target.DestinationIndex < 0 || target.DestinationIndex >= destCount) {
                    return Failure(Error::SlotNotFound,
                                   "Behavior Pout destination index is out of range.");
                }
                outRelation = ValueRelation::Stored;
                outParameter = output->GetDestination(target.DestinationIndex);
                return {};
            }
            outParameter = output;
            return {};
        }
        case SlotKind::Setting:
        case SlotKind::Local:
            if (target.Source != SlotSource::Real) {
                return Failure(Error::InvalidState,
                               "Behavior Local and Setting slots support only Real resolution.");
            }
            outParameter = behavior->GetLocalParameter(resolved.NativeIndex);
            return {};
        default:
            return Failure(Error::SlotNotFound,
                           "Only Target, Pin, Pout, Setting, or Local values can be addressed.");
        }
    }

    Status WriteLiveParameter(CKParameter *parameter,
                              const Parameter::Binding &value,
                              bool propagate) {
        if (!m_Context || !parameter || !Valid(parameter)) {
            return Failure(Error::SourceInvalid,
                           "The addressed Behavior parameter is stale.");
        }
        auto *output = CKParameterOut::Cast(parameter);
        if (!output || propagate)
            return Parameter::Write(m_Context, parameter, value);

        if (output->GetDestinationCount() == 0)
            return Parameter::Write(m_Context, output, value);

        // Keep the destination array on a CK-owned object so both swapping it
        // back and destroying either array use the original engine allocator.
        CKParameterOut *parked = m_Context->CreateCKParameterOut(
            nullptr, CKPGUID_INT, TRUE);
        if (!parked)
            return Failure(Error::CreateFailed,
                           "Could not isolate the Behavior Pout for writing.");

        struct RestoreDestinations {
            CKContext *Context;
            CKParameterOut *Output;
            CK_ID OutputId;
            CKParameterOut *Parked;
            bool SwappedBack = false;

            bool Restore() noexcept {
                if (Context->GetObject(OutputId) != Output)
                    return false;
                Engine::SwapDestinations(*Output, *Parked);
                SwappedBack = true;
                return true;
            }

            ~RestoreDestinations() {
                if (!SwappedBack)
                    Restore();
                Context->DestroyObject(Parked);
            }
        } destinations{m_Context, output, output->GetID(), parked};

        Engine::SwapDestinations(*output, *parked);
        Status status = Parameter::Write(m_Context, output, value);
        if (!destinations.Restore())
            return Failure(Error::InvalidState,
                           "The Behavior Pout disappeared during write.");

        // An engine value callback can add relations while the array is
        // parked. Restore the original links before considering those edits.
        for (int index = 0; index < parked->GetDestinationCount(); ++index) {
            CKParameter *dest = parked->GetDestination(index);
            if (!dest || !Valid(dest))
                continue;
            const CKERROR added = output->AddDestination(dest, FALSE);
            if (added != CK_OK && added != CKERR_ALREADYPRESENT)
                return {Error::ValueWriteFailed, added, CKBR_PARAMETERERROR,
                        "Could not retain a destination added during the Behavior Pout write."};
        }
        return status;
    }

    CKContext *m_Context = nullptr;
    Runtime &m_Runtime;
    std::function<ObjectRef(const void *)> m_IssueObjectRef;
    std::unordered_map<CK_ID, std::array<Generation, 2>> m_Generations;
    mutable std::unordered_map<CK_ID, Generation> m_LayoutGenerations;
    std::unordered_map<std::uint64_t, LogicalState> m_Logical;
    GraphModel m_FingerprintModel;
    std::vector<const GraphLink *> m_LinksBySource;
    std::vector<const GraphOperation *> m_OperationsById;
    std::vector<std::uint64_t> m_HiddenNodes;
    mutable std::unordered_map<CKBehaviorLink *, int> m_SourceOrder;
};

} // namespace

std::unique_ptr<GraphSource> MakeCKGraphSource(
    CKContext *context, Runtime &runtime,
    std::function<ObjectRef(const void *)> issueObjectRef) {
    return std::make_unique<CKGraphSource>(
        context, runtime, std::move(issueObjectRef));
}

} // namespace BML::Behavior::Internal
