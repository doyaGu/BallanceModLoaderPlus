#ifndef BML_BEHAVIOR_CKEDIT_H
#define BML_BEHAVIOR_CKEDIT_H

#include <cstdint>
#include <map>
#include <memory>
#include <memory_resource>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "Behavior/Edit/Ops.h"
#include "Behavior/PrototypeCatalog.h"
#include "Behavior/Relations.h"

namespace BML::Behavior::Internal {

enum class PatchState {
    Pending,
    Active,
    Disabled,
    Closing,
    Conflicted,
    Closed,
    Failed,
};

enum class RevertSubject {
    Node,
    PinSource,
    Link,
    Value,
};

enum class PinSourceKind {
    None,
    Direct,
    Shared,
};

struct PinSource {
    PinSourceKind Kind = PinSourceKind::None;
    std::uint64_t Object = 0;

    friend bool operator==(const PinSource &, const PinSource &) = default;
};

struct RevertConflict {
    RevertSubject Subject = RevertSubject::PinSource;
    GraphEndpoint Pin;
    ObjectRef Link;
    PinSource Before;
    PinSource Expected;
    PinSource Actual;
    Status Diagnostic;
};

class Patch final {
public:
    Patch();
    ~Patch();
    Patch(const Patch &) = delete;
    Patch &operator=(const Patch &) = delete;
    Patch(Patch &&) noexcept;
    Patch &operator=(Patch &&) noexcept;

    [[nodiscard]] explicit operator bool() const noexcept;
    [[nodiscard]] PatchState State() const noexcept;
    [[nodiscard]] Status Diagnostic() const;
    [[nodiscard]] Status ApplyFailure() const;
    [[nodiscard]] Status RestoreFailure() const;
    [[nodiscard]] std::vector<RevertConflict> Conflicts() const;

private:
    struct Journal;
    std::shared_ptr<Journal> m_Journal;

    friend class CKEdit;
};

// The CK2 adapter for one live graph. Patch requests made by an author
// callback are published only by ProcessFrame at the next safe point.
class CKEdit final {
public:
    CKEdit(CKContext *context, Runtime &runtime, PrototypeCatalog *catalog,
           GraphSource &graph);
    ~CKEdit();

    class ScopedLoadWindow final {
    public:
        ScopedLoadWindow() = default;
        ScopedLoadWindow(CKEdit *edit, CKBehavior *root) noexcept
            : m_Edit(edit), m_Previous(edit ? edit->m_LoadWindowRoot : LoadWindowRoot{}) {
            if (m_Edit) {
                m_Edit->m_LoadWindowRoot = root
                    ? LoadWindowRoot{root->GetID(), root}
                    : LoadWindowRoot{};
            }
        }
        ~ScopedLoadWindow() {
            if (m_Edit)
                m_Edit->m_LoadWindowRoot = m_Previous;
        }
        ScopedLoadWindow(const ScopedLoadWindow &) = delete;
        ScopedLoadWindow &operator=(const ScopedLoadWindow &) = delete;
        ScopedLoadWindow(ScopedLoadWindow &&other) noexcept
            : m_Edit(std::exchange(other.m_Edit, nullptr)),
              m_Previous(std::exchange(other.m_Previous, LoadWindowRoot{})) {}
        ScopedLoadWindow &operator=(ScopedLoadWindow &&other) noexcept {
            if (this != &other) {
                if (m_Edit)
                    m_Edit->m_LoadWindowRoot = m_Previous;
                m_Edit = std::exchange(other.m_Edit, nullptr);
                m_Previous = std::exchange(other.m_Previous, LoadWindowRoot{});
            }
            return *this;
        }

    private:
        struct LoadWindowRoot {
            CK_ID Id = 0;
            CKObject *Address = nullptr;
        };

        CKEdit *m_Edit = nullptr;
        LoadWindowRoot m_Previous{};

        friend class CKEdit;
    };

    [[nodiscard]] ScopedLoadWindow EnterLoadWindow(CKBehavior *script) noexcept {
        return ScopedLoadWindow(this, script);
    }

    // Legacy Edits name native objects directly.
    Status Begin(CKBehavior *graph, PatchKey key, Ops &out);
    Status Use(Ops &edit, CKBehavior *behavior, Node &out);
    Status Use(Ops &edit, CKBehaviorLink *link, Link &out);
    Status Add(Ops &edit, BlockSpec block, Node &out,
               NodeRole role = NodeRole::Logical);
    Status AddGraph(Ops &edit, std::string name, int priority, Node &out,
                    NodeRole role = NodeRole::Logical);
    // A defining Patch is a Script body; see Patch::Journal::Defines.
    Status Apply(const Ops &edit, Patch &out,
                 std::shared_ptr<const CallbackAdmission> admission = {},
                 bool defines = false);
    // Reads back the live Node an applied Edit gave this handle. Busy while
    // the Patch is still waiting for its safe point.
    Status ResolveNode(const Patch &patch, Node handle,
                       CKBehavior *&out) const;
    // Resolves an installation-owned symbolic Port for one access. No native
    // parameter pointer escapes the adapter, and every call revalidates the
    // Patch state and live Layout.
    Status ReadValue(const Patch &patch, Port port, GraphValue &out) const;
    Status WriteValue(const Patch &patch, Port port,
                      const Parameter::Binding &value) const;
    struct LocalWrite {
        const Patch *Installation;
        Port Local;
        Parameter::Binding Value;
    };
    Status WriteLocals(const std::vector<LocalWrite> &writes) const;
    // Invalidates an installation whose graph is being deleted by CK and
    // closes callback admission immediately. Its journal retains any native
    // objects CK2 skipped until the next safe point retires them.
    void GraphDeleted(Patch &patch, const std::set<CK_ID> &deleting);
    [[nodiscard]] bool OwnsAny(const Patch &patch,
                               const std::set<CK_ID> &objects) const;
    // CK can delete a dynamically created Node before its parent graph during
    // world teardown. Retire that installation and retain enough Link state
    // to reconnect the surviving graph at the next safe point.
    void InstallationDeleted(Patch &patch);
    void ObjectsToBeDeleted(const CK_ID *ids, int count);
    Status Close(Patch &patch);
    // Stops Hooks without restoring native graph state or invoking Release.
    // The aggregate owner schedules the inverse at its next safe point.
    void CloseAdmission(Patch &patch) noexcept;
    void ProcessFrame();
    [[nodiscard]] bool NeedsFrameProcessing() const noexcept;

    [[nodiscard]] std::uint64_t TopologyFingerprint(CKBehavior *graph) const;
    // Aggregate authoring must not publish the first graph of a composed Edit
    // when CK is still dispatching a callback for another graph. The caller
    // retains the whole definition and retries it at the next safe point.
    [[nodiscard]] bool CanPublish() const noexcept;
    [[nodiscard]] bool CanPublishFor(CKBehavior *graph) const noexcept;

private:
    Status Ready() const;
    [[nodiscard]] bool InDispatch() const noexcept;
    Status ApplyNow(const Ops &edit,
                    const std::shared_ptr<Patch::Journal> &journal);
    Status CloseNow(const std::shared_ptr<Patch::Journal> &journal);
    Status ResolvePort(const Patch &patch, Port port,
                       CKBehavior *&behavior, SlotInfo &slot) const;
    Status Materialize(std::uint64_t graphId, CKBehavior *graph);
    // Drops each Link of the graph that no Patch overlays any more, with its
    // chain. Their recorded base would otherwise outlive every Patch on the
    // Link, and a later foreign change to it would fail new Splices and
    // Redirects of it, and Materialize for every Patch on the graph, with
    // GraphChanged.
    void ForgetUnusedLinks(std::uint64_t graphId);
    Status PublishLogicalGraph(std::uint64_t graphId);
    void AdoptGraph(CKBehavior *graph);
    void CloseAdmission(Patch::Journal &journal) noexcept;
    [[nodiscard]] bool HasSurvivors(const Patch::Journal &journal,
                                    const std::set<CK_ID> &deleting) const;

    struct Request;
    void Queue(Request request);

    struct Links;
    class Transaction;

    CKContext *m_Context = nullptr;
    Runtime &m_Runtime;
    PrototypeCatalog *m_Catalog = nullptr;
    GraphSource &m_Graph;
    std::thread::id m_Thread;
    std::map<std::uint64_t, Topology> m_Topology;
    std::map<std::uint64_t, Relations> m_Relations;
    std::map<std::uint64_t, std::set<PatchKey>> m_Active;
    std::map<std::uint64_t,
             std::set<std::pair<PatchKey, std::uint32_t>>> m_LostOverlays;
    // Replace, Remove, and Reconnect change the native graph rather than
    // projecting a composable Link overlay. Other Patches wait until their
    // exact inverse has restored those Nodes and Links.
    std::set<std::uint64_t> m_StructuralEdits;
    std::unique_ptr<Links> m_Links;
    // Journals that have published, so an Edit can be refused when it names
    // an object another active Patch introduced.
    std::pmr::vector<std::weak_ptr<Patch::Journal>> m_Published;
    std::vector<Request> m_Queue;
    [[nodiscard]] bool Deferred() const noexcept;
    [[nodiscard]] bool CanEditLoadWindowGraph(CKBehavior *graph) const noexcept;
    [[nodiscard]] bool DeferredFor(CKBehavior *graph) const noexcept;

    // ProcessFrame re-enters through CK's SequenceToBeDeleted notification
    // while it destroys Patch objects. Nested requests wait for the next
    // safe point instead of running inside a half-finished Apply or revert.
    bool m_Processing = false;
    // Depth of the synchronous ApplyNow/CloseNow publishing to CK right now.
    // A native teardown or EDITED callback that reaches Apply or Close from
    // inside it is treated like a request made during dispatch.
    int m_Publishing = 0;
    // Stamped identity of the newly deserialized inactive script currently
    // inside DispatchLoadScript; resolved through CKContext before use.
    ScopedLoadWindow::LoadWindowRoot m_LoadWindowRoot{};
};

} // namespace BML::Behavior::Internal

#endif // BML_BEHAVIOR_CKEDIT_H
