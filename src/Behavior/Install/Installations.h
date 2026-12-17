#ifndef BML_BEHAVIOR_INSTALL_INSTALLATIONS_H
#define BML_BEHAVIOR_INSTALL_INSTALLATIONS_H

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "Behavior/CKEdit.h"
#include "Behavior/Edit/Program.h"
#include "Behavior/Install/Selection.h"
#include "Behavior/Sessions.h"

namespace BML::Behavior::Internal {

using PatchId = std::uintptr_t;
using PlanId = std::uint64_t;
inline constexpr std::uint32_t RootGraphScope = 1;

struct PatchInfo {
    PatchState State = PatchState::Closed;
    Status LastStatus;
    Status ApplyFailure;
    Status RestoreFailure;
    std::vector<RevertConflict> Conflicts;
};

// Owns every live graph installation a Mod generation asked for. A Patch is a
// definition whose targets name Graphs in the current world; a Plan is one
// whose rules select Scripts and is installed again into every later world
// through Selections. Both share one lifecycle: a requested definition, the
// prefix actually applied, the previous definition to fall back to, and the
// failures met on the way. CKEdit remains the CK2 graph transaction adapter.
class Installations final : private Program::Resolver {
public:
    using ResolveObject = std::function<CKObject *(const ObjectRef &)>;
    using IssueObject = std::function<ObjectRef(CKObject *)>;
    enum class SymbolKind {
        Node,
        Port,
    };

    struct SymbolRef {
        std::uint64_t Binding = 0;
        std::uint32_t Scope = RootGraphScope;
        std::uint32_t Handle = 0;

        friend bool operator<(const SymbolRef &left,
                              const SymbolRef &right) noexcept {
            return std::tie(left.Binding, left.Scope, left.Handle) <
                std::tie(right.Binding, right.Scope, right.Handle);
        }
        friend bool operator==(const SymbolRef &, const SymbolRef &) = default;
    };

    // Maps one handle in an author's edit program onto the symbol compiled in
    // the canonical Graph Edit. Scope keeps nested Graph symbols local.
    struct Symbol {
        SymbolKind Kind = SymbolKind::Node;
        Node NodeValue;
        Port PortValue;

        friend bool operator==(const Symbol &, const Symbol &) = default;
    };
    using SymbolMap = std::map<SymbolRef, Symbol>;
    using Inputs = std::map<SymbolRef, Parameter::Binding>;

    struct PortQuery {
        std::uint64_t Binding = 0;
        std::uint32_t Scope = RootGraphScope;
        std::uint32_t Handle = 0;
        std::optional<Slot> Selector;
    };

    struct PlanInstance {
        std::uint32_t Rule = 0;
        std::uint64_t PlanRevision = 0;
        std::uint64_t Binding = 0;
        InstallationInfo Value;
    };

    struct InstalledEdit {
        InstallationInfo Value;
        std::uint64_t Binding = 0;
        std::uint64_t NativeBinding = 0;
    };

    enum class SubmissionState {
        Pending = 1, Applied, Failed, Disabled, Partial, Closing, Conflicted
    };

    struct SubmissionInfo {
        SubmissionState State = SubmissionState::Pending;
        Status ApplyFailure;
        Status RestoreFailure;
        bool RequestedEnabled = true;
    };

    struct Target {
        ObjectRef Graph;
        std::uint64_t Fingerprint = 0;
        std::uint64_t Binding = 0;
        std::shared_ptr<const Program> Body;
        SymbolMap Symbols;
        std::shared_ptr<Inputs> Values;
    };

    struct Rule {
        ScriptSelection Scripts;
        std::uint64_t Binding = 0;
        std::shared_ptr<const Program> Body;
        SymbolMap Symbols;
        std::shared_ptr<Inputs> Values;
    };

    Status SubmitEdit(const SessionOwner &owner, std::string name, bool graphOwned,
                      std::vector<Target> targets, std::vector<Rule> rules,
                      std::uintptr_t &out, bool enabled = true);
    Status SetSubmissionEnabled(const SessionOwner &owner, std::uintptr_t id, bool enabled);
    Status ReplaceSubmission(const SessionOwner &owner, std::uintptr_t id,
                             std::vector<Target> targets, std::vector<Rule> rules);
    Status ReadSubmissionBindings(const SessionOwner &owner, std::uintptr_t id,
                                  std::vector<std::uint64_t> &out) const;
    Status ListInstallations(const SessionOwner &owner, std::uintptr_t id,
                             std::vector<InstalledEdit> &out) const;
    Status ResolveInstallationNode(const SessionOwner &owner, std::uintptr_t id,
                                   const InstalledEdit &installed, const SymbolRef &node,
                                   ObjectRef &out) const;
    PatchId SubmittedPatch(const SessionOwner &owner, std::uintptr_t id) const;
    PlanId SubmittedPlan(const SessionOwner &owner, std::uintptr_t id) const;
    Status ReadSubmission(const SessionOwner &owner, std::uintptr_t id,
                          SubmissionInfo &out) const;
    Status FindInstallation(const SessionOwner &owner, std::uintptr_t id,
                            const ObjectRef &graph, std::uint64_t binding,
                            InstalledEdit &out) const;
    Status ReadInstallation(const SessionOwner &owner, std::uintptr_t id,
                            const InstalledEdit &installed, const PortQuery &port,
                            GraphValue &out) const;
    Status WriteInstallation(const SessionOwner &owner, std::uintptr_t id,
                             const InstalledEdit &installed, const PortQuery &port,
                             const Parameter::Binding &value);
    Status SetInputs(const SessionOwner &owner, std::uintptr_t id,
                     std::span<const PortQuery> ports, const Parameter::Binding &value);
    Status CloseSubmission(const SessionOwner &owner, std::uintptr_t id);

    Installations(CKContext *context, Runtime &runtime,
                  PrototypeCatalog *catalog, GraphSource &graph,
                  ResolveObject resolveObject, IssueObject issueObject);
    ~Installations();

    Installations(const Installations &) = delete;
    Installations &operator=(const Installations &) = delete;

    // Legacy Edits name native objects directly and install as one Patch.
    Status Begin(const SessionOwner &owner, CKBehavior *graph,
                 std::string name, Ops &out);
    Status Use(Ops &edit, CKBehavior *behavior, Node &out);
    Status Use(Ops &edit, CKBehaviorLink *link, Link &out);
    Status Add(Ops &edit, BlockSpec block, Node &out) override;
    Status AddGraph(Ops &edit, std::string name, int priority,
                    Node &out) override;
    Status Apply(const SessionOwner &owner, const Ops &edit, PatchId &out,
                 const std::map<std::uint32_t, Node> *handles = nullptr);

    // Patches.
    // Installs a Script body. It closes without waiting for the Patches built
    // on it, since the Script root is destroyed right after.
    Status Define(const SessionOwner &owner, const ObjectRef &graph,
                  std::string name, Program edit, PatchId &out);
    Status Read(const SessionOwner &owner, PatchId patch,
                PatchInfo &out) const;
    // Issues a reference for a Node this Patch named. Busy while the Patch is
    // still waiting for its safe point.
    Status ResolveNode(const SessionOwner &owner, PatchId patch,
                       const SymbolRef &node, ObjectRef &out) const;
    Status ReadValue(const SessionOwner &owner, PatchId patch,
                     const PortQuery &port, GraphValue &out) const;
    Status WriteValue(const SessionOwner &owner, PatchId patch,
                      const PortQuery &port,
                      const Parameter::Binding &value);
    Status Close(const SessionOwner &owner, PatchId patch);

    // Plans.
    Status ReadPlan(const SessionOwner &owner, PlanId plan,
                    PlanInfo &out) const;
    Status ReadPlanInstances(const SessionOwner &owner, PlanId plan,
                             std::vector<PlanInstance> &out) const;
    Status ResolvePlanNode(const SessionOwner &owner, PlanId plan,
                           const PlanInstance &instance,
                           const SymbolRef &node, ObjectRef &out) const;
    Status ReadPlanValue(const SessionOwner &owner, PlanId plan,
                         const PlanInstance &instance, const PortQuery &port,
                         GraphValue &out) const;
    Status WritePlanValue(const SessionOwner &owner, PlanId plan,
                          const PlanInstance &instance, const PortQuery &port,
                          const Parameter::Binding &value);
    Status ClosePlan(const SessionOwner &owner, PlanId plan);

    // One bare Script Selection with a single canonical body, for the Behavior
    // test interface.
    Status SubmitSelection(const SessionOwner &owner, ScriptSelection target,
                           std::string name, Program edit,
                           SelectionId &out);
    Status ReadSelection(const SessionOwner &owner, SelectionId selection,
                         PlanInfo &out) const;
    Status CloseSelection(const SessionOwner &owner, SelectionId selection);

    // Retires every Plan and Patch the owner holds.
    Status RetireOwner(const std::string &ownerId);

    // Script load and unload only change the known Plan targets; Plans are
    // reconciled against them at ProcessFrame.
    Status LoadScript(std::string name, ObjectRef script);
    [[nodiscard]] CKEdit::ScopedLoadWindow EnterLoadWindow(CKBehavior *script) noexcept {
        return m_Edit.EnterLoadWindow(script);
    }
    void RemoveObject(std::uint32_t domain, std::uint32_t slot);
    void ObjectsToBeDeleted(const CK_ID *ids, int count, std::uint32_t domain);
    // A world reset leaves the Plan world first, before Scripts reset, and
    // closes every Patch afterwards.
    Status LeaveWorld();
    void ResetWorld();
    // Reports only a failure to reconcile Plan Selections. Patch failures stay
    // on the Patch.
    Status ProcessFrame();

private:
    class PlanWorld;

    enum class InstallGoal {
        Enabled,
        Disabled,
        Closed,
    };

    enum class InstallRecovery {
        None,
        Previous,
        Blocked,
    };

    template <class Definition>
    struct Record {
        std::uint64_t Id = 0;
        SessionOwner Owner;
        std::shared_ptr<CallbackAdmission> Admission;
        std::string Name;
        InstallGoal Goal = InstallGoal::Enabled;
        InstallRecovery Recovery = InstallRecovery::None;
        std::uint64_t Revision = 1;
        std::uint64_t SettledRevision = 1;
        Status LastStatus;
        Status PrimaryFailure;
        Status RecoveryFailure;
        std::optional<std::size_t> ApplyAt;
        std::optional<std::size_t> RestoreAt;
        // Only a Plan names the Script its failing rule selects.
        std::string ApplyScript;
        std::string RestoreScript;
        // Definition bindings are never reused while this handle lives;
        // retired tokens keep stale symbols from aliasing later definitions.
        std::set<std::uint64_t> DefinitionBindings;
        // Requested is the last requested content. Applied describes the
        // installed prefix while a replacement is being reconciled. Previous
        // is the last complete definition to restore when new content cannot
        // be installed.
        std::vector<Definition> Requested;
        std::vector<Definition> Applied;
        std::vector<Definition> Previous;
        // SetInput calls made after Replace but before its safe point.
        std::set<SymbolRef> PendingInputs;
        std::optional<std::size_t> RestoreFrom;
    };

    struct PatchRecord : Record<Target> {
        static constexpr bool IsPlan = false;

        struct ResolvedSymbol {
            ResolvedSymbol() = default;
            ResolvedSymbol(std::size_t scopeIndex, Node node)
                : ScopeIndex(scopeIndex), Kind(SymbolKind::Node),
                  NodeValue(node) {}
            ResolvedSymbol(std::size_t scopeIndex, Port port)
                : ScopeIndex(scopeIndex), Kind(SymbolKind::Port),
                  PortValue(std::move(port)) {}

            std::size_t ScopeIndex = 0;
            SymbolKind Kind = SymbolKind::Node;
            Node NodeValue;
            Port PortValue;
        };

        struct Scope {
            std::uint32_t Id = 0;
            std::size_t Target = 0;
            CK_ID Graph = 0;
            Patch Value;
            Program::ResolvedSymbols Symbols;
        };

        CK_ID Graph = 0;
        bool TargetDeleted = false;
        // A Script body; see Define.
        bool Defines = false;
        // Graph ownership begins at publication. Detaching releases the
        // submission's handle without shortening any target's lifetime.
        enum class Ownership { Submission, Graph, DetachedGraph };
        Ownership Lifetime = Ownership::Submission;
        std::set<std::size_t> RetiredTargets;
        bool NeedsTargetCleanup = false;
        std::vector<Scope> Scopes;
        // Public handle -> resolved symbol in one installed scope.
        std::map<SymbolRef, ResolvedSymbol> Symbols;
    };

    struct Submission {
        SessionOwner Owner;
        PatchId Patch = 0;
        PlanId Plan = 0;
        bool GraphOwned = false;
        bool Closing = false;
    };

    Status ReadInstallations(const Submission &submission,
                             std::vector<InstalledEdit> &out) const;
    Status ValidateInstallation(const Submission &submission,
                                 const InstalledEdit &installed,
                                 std::uint64_t &binding) const;
    void TransferToGraph(const Submission &submission);

    struct PlanRecord : Record<Rule> {
        static constexpr bool IsPlan = true;

        struct Selection {
            SelectionId Id = 0;
            // The Plan's current public binding may change even when this
            // Selection keeps its existing graph installations.
            std::uint64_t Binding = 0;
        };

        // The Selection that keeps each applied rule installed, parallel to
        // Applied.
        std::vector<Selection> Selections;
    };

    [[nodiscard]] Status Ready() const;
    [[nodiscard]] PatchId NextId();
    [[nodiscard]] PlanId NextPlanId();
    static std::shared_ptr<CallbackAdmission> OpenAdmission(
        const SessionOwner &owner,
        std::shared_ptr<const CallbackAdmission> parent = {});
    static Status Validate(const std::vector<Target> &targets, bool replacing);
    static Status Validate(const std::vector<Rule> &rules, bool replacing);

    Status Submit(const SessionOwner &owner, std::string name,
                  std::vector<Rule> rules, PlanId &out, bool enabled);
    Status Apply(const SessionOwner &owner, std::string name,
                 std::vector<Target> targets, PatchId &out,
                 std::shared_ptr<const CallbackAdmission> parentAdmission,
                 bool defines = false, Status *recovery = nullptr, bool enabled = true);
    Status Install(PatchRecord &patch);
    Status InstallFrom(PatchRecord &patch,
                       const std::vector<Target> &definition,
                       std::size_t target);
    Status InstallFrom(PlanRecord &plan, const std::vector<Rule> &definition,
                       std::size_t rule);
    Status InstallScope(const SessionOwner &owner, const PatchKey &patch,
                        const ObjectRef &graph, const Program &edit,
                        std::uint32_t scope, std::size_t target,
                        PatchRecord &out,
                        const SymbolMap *authorSymbols, const Inputs *values);
    Status PublishScope(const SessionOwner &owner, const PatchKey &patch,
                        const ObjectRef &graph, const Program &edit,
                        Ops resolved,
                        Program::ResolvedSymbols compiled,
                        std::uint32_t scope, std::size_t target,
                        PatchRecord &out,
                        const SymbolMap *authorSymbols, const Inputs *values);
    Status Uninstall(PatchRecord &patch, std::size_t target);
    Status Uninstall(PlanRecord &plan, std::size_t rule);
    void CloseAdmission(PatchRecord &patch);
    Status Close(PatchRecord &patch);
    void Retire(PatchRecord &patch) { CloseAdmission(patch); }
    static void Retire(PlanRecord &plan) { plan.Goal = InstallGoal::Closed; }
    void Settle(PatchRecord &patch);
    static void Settle(PlanRecord &) {}
    static Status CanRefresh(const PatchRecord &, std::size_t) { return {}; }
    Status CanRefresh(const PlanRecord &plan, std::size_t prefix) const;
    static Status Refresh(PatchRecord &, std::size_t) { return {}; }
    Status Refresh(PlanRecord &plan, std::size_t prefix);

    template <class R>
    Status Reconcile(R &record);
    template <class R>
    Status UpdateRetainedInputs(R &record, std::size_t prefix);
    Status Fallback(PatchRecord &patch, std::size_t prefix,
                    const Status &requestedFailure);
    Status Fallback(PlanRecord &plan, std::size_t prefix,
                    const Status &requestedFailure);
    template <class R>
    Status SetGoal(R &record, bool active);
    template <class R, class Definition>
    Status Redefine(R &record, std::vector<Definition> definitions);
    Status RetireRecords(const std::string &ownerId);
    void Collect();

    [[nodiscard]] PatchState State(const PatchRecord &patch) const;
    [[nodiscard]] PlanState State(const PlanRecord &plan) const;
    [[nodiscard]] Status LastStatus(const PatchRecord &patch) const;
    [[nodiscard]] Status RestoreFailure(const PatchRecord &patch) const;
    [[nodiscard]] static bool Installed(const PatchRecord &patch) noexcept {
        return !patch.Scopes.empty();
    }
    [[nodiscard]] static bool Installed(const PlanRecord &plan) noexcept {
        return !plan.Selections.empty();
    }
    template <class R>
    [[nodiscard]] static bool HasPendingChange(const R &record);
    Status ResolvePort(const PatchRecord &patch, const PortQuery &query,
                       Port &out) const;
    Status FindPlanInstance(const PlanRecord &plan,
                            const PlanInstance &instance,
                            PatchId &out) const;

    Status Begin(const PatchKey &patch, const ObjectRef &graph,
                 Ops &out, GraphModel &base) override;
    Status UseNode(Ops &edit, const ObjectRef &node, Node &out) override;
    Status UseLink(Ops &edit, const ObjectRef &link, Link &out) override;
    Status ReadPatternValue(const GraphNode &node, const Slot &slot,
                            GraphValue &out) override;
    Status Tap(Ops &edit, Port source,
               const HookBlock::Hook &hook) override;
    Status Interpose(Ops &edit, Link link,
                     const HookBlock::Hook &hook) override;
    Status Interpose(Ops &edit, Port source, Port sink,
                     const HookBlock::Hook &hook) override;

    CKEdit m_Edit;
    Selections m_Selections;
    CKContext *m_Context = nullptr;
    GraphSource &m_Graph;
    ResolveObject m_ResolveObject;
    IssueObject m_IssueObject;
    std::thread::id m_Thread;
    PatchId m_NextId = 1;
    PlanId m_NextPlanId = 1;
    std::uintptr_t m_NextSubmission = 1;
    std::map<std::uintptr_t, Submission> m_Submissions;
    std::map<PatchId, PatchRecord> m_Patches;
    std::map<PlanId, PlanRecord> m_Plans;
};

} // namespace BML::Behavior::Internal

#endif // BML_BEHAVIOR_INSTALL_INSTALLATIONS_H
