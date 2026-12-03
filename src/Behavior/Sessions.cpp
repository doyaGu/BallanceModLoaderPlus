#include "Behavior/Sessions.h"

#include <iterator>
#include <limits>
#include <utility>

#include "Behavior/FrameStore.h"

namespace BML::Behavior::Internal {
namespace {

Status Fail(Error error, std::string message) {
    return {error, CK_OK, CKBR_OK, std::move(message)};
}

RunResult FailedRun(Error error, std::string message) {
    return {Fail(error, std::move(message)), RunState::Failed,
            CKBR_BEHAVIORERROR, {}};
}

RunState RunStateOf(ExecutionState state) noexcept {
    switch (state) {
    case ExecutionState::Idle:
        return RunState::Ready;
    case ExecutionState::Pending:
    case ExecutionState::Running:
        return RunState::Pending;
    case ExecutionState::Closing:
    case ExecutionState::Closed:
    case ExecutionState::Failed:
        return RunState::Failed;
    }
    return RunState::Failed;
}

void RefreshRunInfo(const Runtime &runtime, const Instance &instance,
                    RunInfo &info) {
    if (info.State == RunState::Failed && info.LastStatus.Code != Error::None)
        return;
    info.State = RunStateOf(runtime.State(instance));
    if (info.State != RunState::Failed)
        return;
    Status failure = runtime.InstanceFailure(instance);
    if (!failure)
        info.LastStatus = std::move(failure);
}

} // namespace

Sessions::Sessions(Runtime &runtime, PrototypeCatalog *catalog,
                   std::unique_ptr<GraphSource> graph)
    : m_Runtime(runtime), m_Catalog(catalog), m_Graph(std::move(graph)),
      m_Thread(std::this_thread::get_id()) {}

Sessions::~Sessions() {
    if (std::this_thread::get_id() == m_Thread) {
        RetireWorldHandles();
        m_Runtime.ClosePending();
    }
}

std::uint64_t Sessions::RegisterOwner(std::string ownerId) {
    if (ownerId.empty() || std::this_thread::get_id() != m_Thread)
        return 0;
    auto existing = m_Owners.find(ownerId);
    if (existing != m_Owners.end() &&
        existing->second.State != OwnerState::Released) {
        const std::uint64_t retiring = existing->second.Generation;
        CloseOwner(ownerId, retiring);
        (void) DrainOwner(ownerId, retiring);
        // Author Release may register this owner while the retired generation
        // drains. That registration satisfies the outer request; replacing it
        // would orphan its Sessions and Runs.
        existing = m_Owners.find(ownerId);
        if (existing != m_Owners.end() &&
            existing->second.State != OwnerState::Released) {
            return existing->second.State == OwnerState::Active
                ? existing->second.Generation : 0;
        }
    }
    if (m_NextOwnerGeneration == 0)
        return 0;
    const std::uint64_t generation = m_NextOwnerGeneration++;
    m_Owners[ownerId] = {ownerId, generation, OwnerState::Active};
    return generation;
}

void Sessions::StopOwnerAdmission(const std::string &ownerId) noexcept {
    if(std::this_thread::get_id()!=m_Thread)return;
    auto owner=m_Owners.find(ownerId);
    if(owner==m_Owners.end()||owner->second.State!=OwnerState::Active)return;
    owner->second.State=OwnerState::Retiring;
    for(auto &[id,session]:m_Sessions)if(session.OwnerId==ownerId)session.Admission->Close();
}

Status Sessions::RetireOwner(const std::string &ownerId) {
    if (std::this_thread::get_id() != m_Thread)
        return Fail(Error::WrongThread,
                    "Behavior owners can only retire on the game thread.");
    const auto owner = m_Owners.find(ownerId);
    if (owner == m_Owners.end() || owner->second.State == OwnerState::Released)
        return {};
    const std::uint64_t generation = owner->second.Generation;
    CloseOwner(ownerId, generation);
    return DrainOwner(ownerId, generation);
}

Status Sessions::OpenSession(const std::string &ownerId,
                              std::uintptr_t &sessionId) {
    sessionId = 0;
    Status ready = Ready();
    if (!ready)
        return ready;
    const auto owner = m_Owners.find(ownerId);
    if (owner == m_Owners.end() || owner->second.State != OwnerState::Active)
        return Fail(Error::InvalidState, "The Mod is not an active Behavior owner.");
    const std::uintptr_t id = NextId();
    if (!id)
        return Fail(Error::InvalidState, "Behavior session ids are exhausted.");
    m_Sessions.emplace(id, Session{id, ownerId, owner->second.Generation,
                                  std::make_shared<SessionAdmission>(id)});
    sessionId = id;
    return {};
}

void Sessions::CloseSession(std::uintptr_t sessionId) {
    if (!sessionId || !Ready())
        return;
    const auto session = m_Sessions.find(sessionId);
    if (session == m_Sessions.end())
        return;
    session->second.Admission->Close();
    for (auto run = m_Runs.begin(); run != m_Runs.end();) {
        if (run->second->SessionId != sessionId) {
            ++run;
            continue;
        }
        QueueClose(std::move(run->second));
        run = m_Runs.erase(run);
    }
    for (auto watch = m_Watches.begin(); watch != m_Watches.end();) {
        if (watch->second.SessionId != sessionId) {
            ++watch;
            continue;
        }
        QueueWatch(std::move(watch->second.OwnerId), watch->second.OwnerGeneration,
                   std::move(watch->second.Value));
        watch = m_Watches.erase(watch);
    }
    m_Sessions.erase(session);
}

Status Sessions::ReadOwner(std::uintptr_t sessionId, SessionOwner &out) const {
    out = {};
    Status ready = Ready();
    if (!ready)
        return ready;
    const Session *session = FindSession(sessionId);
    if (!session || !SessionIsActive(*session))
        return Fail(Error::InvalidState,
                    "The Behavior Session is stale or retiring.");
    out = {session->OwnerId, session->OwnerGeneration, session->Admission};
    return {};
}

Status Sessions::ReadOwner(const std::string &ownerId,
                           SessionOwner &out) const {
    out = {};
    Status ready = Ready();
    if (!ready)
        return ready;
    const auto owner = m_Owners.find(ownerId);
    if (owner == m_Owners.end() || owner->second.State != OwnerState::Active)
        return Fail(Error::InvalidState, "The Mod is not an active Behavior owner.");
    out = {owner->second.Id, owner->second.Generation};
    return {};
}

OpenRun Sessions::Call(std::uintptr_t sessionId, CKBeObject *owner,
                       const BlockSpec &block, const Slot &input,
                       FrameRetention retention) {
    Status ready = Ready();
    if (!ready)
        return {std::move(ready), 0, {}};
    const Session *found = FindSession(sessionId);
    if (!found || !SessionIsActive(*found))
        return {Fail(Error::InvalidState, "The Behavior session is stale."), 0, {}};
    // Provider code may close the Session. AddRun checks it again.
    const Session session = *found;

    CallResult called = m_Runtime.Call(owner, block, input, nullptr, retention);
    if (!called.Handle)
        return {std::move(called.Detail), 0, {}};
    RunResult result = std::move(called.Run);
    if (result.Detail && !called.Detail)
        result.Detail = std::move(called.Detail);
    return AddRun(session, RunKind::Call, std::move(called.Handle),
                  std::move(result), called.Detached,
                  {called.Descriptor.Prototype,
                   called.Descriptor.ProviderGeneration});
}

OpenRun Sessions::Start(std::uintptr_t sessionId, CKBeObject *owner,
                        const BlockSpec &block, const Slot &input,
                        FrameRetention retention) {
    Status ready = Ready();
    if (!ready)
        return {std::move(ready), 0, {}};
    const Session *found = FindSession(sessionId);
    if (!found || !SessionIsActive(*found))
        return {Fail(Error::InvalidState, "The Behavior session is stale."), 0, {}};
    // Provider code may close the Session. AddRun checks it again.
    const Session session = *found;

    CreateResult created = m_Runtime.Instantiate(owner, block, nullptr,
                                                 retention);
    if (!created)
        return {std::move(created.Detail), 0, {}};
    RunResult result = m_Runtime.StartTask(created.Handle, input);
    if (result.State == RunState::Pending) {
        Status continued = m_Runtime.Continue(created.Handle);
        if (!continued && result.Detail)
            result.Detail = std::move(continued);
    }
    return AddRun(session, RunKind::Task, std::move(created.Handle),
                  std::move(result), created.Detached,
                  {created.Descriptor.Prototype,
                   created.Descriptor.ProviderGeneration});
}

OpenRun Sessions::Spawn(std::uintptr_t sessionId, CKBeObject *owner,
                        const BlockSpec &block, FrameRetention retention) {
    Status ready = Ready();
    if (!ready)
        return {std::move(ready), 0, {}};
    const Session *found = FindSession(sessionId);
    if (!found || !SessionIsActive(*found))
        return {Fail(Error::InvalidState, "The Behavior session is stale."), 0, {}};
    // Provider code may close the Session. AddRun checks it again.
    const Session session = *found;
    CreateResult created = m_Runtime.Instantiate(owner, block, nullptr,
                                                 retention);
    if (!created)
        return {std::move(created.Detail), 0, {}};
    RunResult result;
    result.State = RunState::Ready;
    return AddRun(session, RunKind::Instance, std::move(created.Handle),
                  std::move(result), created.Detached,
                  {created.Descriptor.Prototype,
                   created.Descriptor.ProviderGeneration});
}

OpenRun Sessions::Attach(std::uintptr_t sessionId, CKBehavior *graph,
                         const BlockSpec &block, FrameRetention retention) {
    Status ready = Ready();
    if (!ready)
        return {std::move(ready), 0, {}};
    if (!graph)
        return {Fail(Error::OwnerInvalid,
                     "Attach requires a live parent graph."), 0, {}};
    const Session *found = FindSession(sessionId);
    if (!found || !SessionIsActive(*found))
        return {Fail(Error::InvalidState, "The Behavior session is stale."), 0, {}};
    // Provider code may close the Session. AddRun checks it again.
    const Session session = *found;
    CreateResult created = m_Runtime.AttachToGraph(graph, block, nullptr,
                                                   retention);
    if (!created)
        return {std::move(created.Detail), 0, {}};
    RunResult result;
    result.State = RunState::Ready;
    return AddRun(session, RunKind::Instance, std::move(created.Handle),
                  std::move(result), created.Detached,
                  {created.Descriptor.Prototype,
                   created.Descriptor.ProviderGeneration});
}

CKBehavior *Sessions::CreateUnmanaged(CKBehavior *graph,
                                      const BlockSpec &block) {
    const AttachResult created = m_Runtime.AddToGraph(graph, block);
    return created ? created.Block : nullptr;
}

RunResult Sessions::Continue(std::uintptr_t runId) {
    Status ready = Ready();
    if (!ready)
        return {std::move(ready), RunState::Failed, CKBR_BEHAVIORERROR, {}};
    const std::shared_ptr<Run> run = FindRun(runId);
    if (!run || run->Info.Kind != RunKind::Call || !run->Block)
        return FailedRun(Error::InvalidState, "The Run is not a pending Call.");
    Status status = m_Runtime.Continue(run->Block);
    RunInfo &info = run->Info;
    info.LastStatus = status;
    RefreshRunInfo(m_Runtime, run->Block, info);
    if (status)
        info.Kind = RunKind::Task;
    return {std::move(status), info.State, CKBR_OK, {}};
}

RunResult Sessions::Pulse(std::uintptr_t runId, const Slot &input) {
    Status ready = Ready();
    if (!ready)
        return {std::move(ready), RunState::Failed, CKBR_BEHAVIORERROR, {}};
    const std::shared_ptr<Run> run = FindRun(runId);
    if (!run || run->Info.Kind == RunKind::Call || !run->Block)
        return FailedRun(Error::InvalidState,
                         "Pulse requires a live Task or Instance Run.");
    RunResult result = m_Runtime.Pulse(run->Block, input);
    if (result.State == RunState::Pending) {
        Status continued = m_Runtime.Continue(run->Block);
        if (!continued && result.Detail)
            result.Detail = std::move(continued);
    }
    run->Info.LastStatus = result.Detail;
    RefreshRunInfo(m_Runtime, run->Block, run->Info);
    return result;
}

Status Sessions::ReadRun(std::uintptr_t runId, RunInfo &info) const {
    // Runtime::State reports Closed off the game thread; without this guard a
    // healthy Run would read as Failed with a WrongThread diagnostic.
    Status ready = Ready();
    if (!ready)
        return ready;
    const std::shared_ptr<const Run> run = FindRun(runId);
    if (!run)
        return Fail(Error::InvalidState, "The Behavior Run is stale.");
    info = run->Info;
    if (run->Block)
        RefreshRunInfo(m_Runtime, run->Block, info);
    return {};
}

Status Sessions::FindPrototypes(std::uintptr_t sessionId,
                                const PrototypeQuery &query,
                                std::vector<PrototypeInfo> &out) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    if (!m_Catalog || !m_Catalog->TracksRetirement())
        return Fail(Error::Unavailable,
                    "Behavior Prototype discovery is unavailable.");
    return m_Catalog->Find(query, out);
}

Status Sessions::ReadDeclaredLayout(std::uintptr_t sessionId,
                                    PrototypeRef prototype, Layout &out) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    if (!m_Catalog || !m_Catalog->TracksRetirement())
        return Fail(Error::Unavailable,
                    "Behavior Prototype discovery is unavailable.");
    return m_Catalog->DeclaredLayout(prototype, out);
}

Status Sessions::ReadLiveLayout(std::uintptr_t runId, Layout &out) const {
    Status ready = Ready();
    if (!ready)
        return ready;
    const std::shared_ptr<const Run> run = FindRun(runId);
    if (!run)
        return Fail(Error::InvalidState, "Behavior Run handle is stale.");
    return m_Runtime.Describe(run->Block, out);
}

Status Sessions::Set(std::uintptr_t runId,
                     std::uint64_t layoutGeneration, const Slot &slot,
                     const Parameter::Binding &value,
                     std::uint64_t &currentGeneration) {
    currentGeneration = 0;
    Status ready = Ready();
    if (!ready)
        return ready;
    const std::shared_ptr<Run> run = FindRun(runId);
    if (!run || !run->Block)
        return Fail(Error::InvalidState, "Behavior Run handle is stale.");
    if (layoutGeneration &&
        run->Block.LayoutGeneration() != layoutGeneration) {
        return Fail(Error::StaleLayout,
                    "The live Behavior Layout has changed.");
    }
    SlotRef resolved;
    Status status = m_Runtime.Resolve(run->Block, slot, resolved);
    if (!status)
        return status;
    if (slot.Kind == SlotKind::InputParameter)
        status = m_Runtime.SetInput(run->Block, resolved, value);
    else if (slot.Kind == SlotKind::Local)
        status = m_Runtime.SetLocal(run->Block, resolved, value);
    else
        return Fail(Error::InvalidState,
                    "Set accepts a live Pin or Local.");
    if (status)
        currentGeneration = run->Block.LayoutGeneration();
    return status;
}

Status Sessions::Bind(std::uintptr_t runId,
                      std::uint64_t layoutGeneration, const Slot &slot,
                      CKBehavior *source,
                      std::uint64_t sourceLayoutGeneration,
                      const Slot &sourceSlot,
                      Parameter::BindingKind relation,
                      std::uint64_t &currentGeneration) {
    currentGeneration = 0;
    Status ready = Ready();
    if (!ready)
        return ready;
    const std::shared_ptr<Run> run = FindRun(runId);
    if (!run || !run->Block)
        return Fail(Error::InvalidState, "Behavior Run handle is stale.");
    if (layoutGeneration &&
        run->Block.LayoutGeneration() != layoutGeneration) {
        return Fail(Error::StaleLayout,
                    "The live Behavior Layout has changed.");
    }
    GraphSource *graph = m_Graph.get();
    if (slot.Kind != SlotKind::InputParameter)
        return Fail(Error::InvalidState, "Bind accepts a live Pin.");
    if (sourceLayoutGeneration) {
        if (!graph)
            return Fail(Error::Unavailable,
                        "Behavior graph inspection is unavailable.");
        NativeRef reference;
        Layout sourceLayout;
        Status sourceStatus = graph->Refer(source, reference);
        if (sourceStatus)
            sourceStatus = graph->ReadLayout(reference, sourceLayout);
        if (!sourceStatus)
            return sourceStatus;
        if (sourceLayout.Generation != sourceLayoutGeneration) {
            return Fail(Error::StaleLayout,
                        "The source Behavior Layout has changed.");
        }
    }
    SlotRef resolved;
    Status status = m_Runtime.Resolve(run->Block, slot, resolved);
    if (status)
        status = m_Runtime.Bind(run->Block, resolved, source,
                                sourceSlot, relation);
    if (status)
        currentGeneration = run->Block.LayoutGeneration();
    return status;
}

Status Sessions::Configure(std::uintptr_t runId, const BlockSpec &settings,
                           std::uint64_t &layoutGeneration) {
    layoutGeneration = 0;
    Status ready = Ready();
    if (!ready)
        return ready;
    const std::shared_ptr<Run> run = FindRun(runId);
    if (!run || !run->Block)
        return Fail(Error::InvalidState, "Behavior Run handle is stale.");
    // Settings enter provider callbacks, which may close this Run. The shared
    // Run stays alive until Configure returns.
    Status status = m_Runtime.Configure(run->Block, settings);
    // A precondition rejection (for example a pending Task) does not fail the
    // Instance. Runtime records failures only once configuration has begun.
    RefreshRunInfo(m_Runtime, run->Block, run->Info);
    if (status)
        layoutGeneration = run->Block.LayoutGeneration();
    return status;
}

Status Sessions::ReadGraph(std::uintptr_t runId, GraphView view,
                           GraphModel &out) {
    Status ready = Ready();
    if (!ready)
        return ready;
    const std::shared_ptr<Run> run = FindRun(runId);
    if (!run)
        return Fail(Error::InvalidState, "Behavior Run handle is stale.");
    GraphSource *graph = m_Graph.get();
    CKBehavior *behavior = run->Block.Get();
    if (!behavior)
        return Fail(Error::InvalidState,
                    "The Behavior owned by this Run is stale.");
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    Status status = graph->Refer(behavior, reference);
    return status ? graph->Read(reference, view, out) : status;
}

Status Sessions::ReadGraph(std::uintptr_t sessionId, void *root,
                           GraphView view, GraphModel &out) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(root, reference);
    return status ? graph->Read(reference, view, out) : status;
}

Status Sessions::ReadNodeLayout(std::uintptr_t sessionId, void *node,
                                Layout &out) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(node, reference);
    return status ? graph->ReadLayout(reference, out) : status;
}

Status Sessions::ReadGraphValue(std::uintptr_t sessionId, void *node,
                                std::uint64_t layoutGeneration,
                                const Slot &slot, ReadMode mode,
                                GraphValue &out) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(node, reference);
    return status ? graph->ReadValue(
        reference, layoutGeneration, slot, mode, out) : status;
}

Status Sessions::ReadNodeState(std::uintptr_t sessionId, void *node,
                               std::uint64_t expectedLayoutGeneration,
                               SlotKind querySlotKind,
                               std::int32_t querySlotIndex,
                               LiveNodeState &out) {
    out = {};
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(node, reference);
    return status ? graph->ReadNodeState(
        reference, expectedLayoutGeneration, querySlotKind, querySlotIndex, out)
                  : status;
}

Status Sessions::ActivateNode(std::uintptr_t sessionId, void *node,
                              const ActivateRequest &request) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(node, reference);
    return status ? graph->ActivateNode(reference, request) : status;
}

Status Sessions::ReadSlotValue(std::uintptr_t sessionId, void *node,
                               std::uint64_t layoutGeneration,
                               const Slot &slot, SlotSource source,
                               std::int32_t destinationIndex,
                               GraphValue &out) {
    out = {};
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(node, reference);
    return status ? graph->ReadSlotValue(
        reference, layoutGeneration, slot, source, destinationIndex, out)
                  : status;
}

Status Sessions::WriteSlotValue(std::uintptr_t sessionId, void *node,
                                std::uint64_t layoutGeneration,
                                const Slot &slot, SlotSource source,
                                std::int32_t destinationIndex,
                                bool propagate,
                                const Parameter::Binding &value) {
    Status ready = Ready();
    if (!ready)
        return ready;
    SessionOwner owner;
    Status status = ReadOwner(sessionId, owner);
    if (!status)
        return status;
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph inspection is unavailable.");
    NativeRef reference;
    status = graph->Refer(node, reference);
    return status ? graph->WriteSlotValue(
        reference, layoutGeneration, slot, source, destinationIndex, propagate, value)
                  : status;
}

Status Sessions::OpenWatch(std::uintptr_t sessionId, void *root, void *node,
                           WatchSpec spec, PlanCallbackState state,
                           WatchBinding::Function callback,
                           std::uintptr_t &watchId) {
    watchId = 0;
    Status ready = Ready();
    if (!ready)
        return ready;
    const Session *found = FindSession(sessionId);
    if (!found || !SessionIsActive(*found))
        return Fail(Error::InvalidState,
                    "Behavior Session is stale or retiring.");
    GraphSource *graph = m_Graph.get();
    if (!graph)
        return Fail(Error::Unavailable,
                    "Behavior graph observation is unavailable.");
    const Session session = *found;
    Status status;
    if (root) {
        status = graph->Refer(root, spec.Root);
        if (!status)
            return status;
    }
    if (node) {
        status = graph->Refer(node, spec.Node);
        if (!status)
            return status;
    }
    std::shared_ptr<Watch> watch;
    status = Watch::Open(*graph, std::move(spec), std::move(state),
                         std::move(callback), watch);
    if (!status)
        return status;

    Session *current = FindSession(session.Id);
    if (!current || current->OwnerGeneration != session.OwnerGeneration ||
        !SessionIsActive(*current)) {
        watch->Close();
        QueueWatch(session.OwnerId, session.OwnerGeneration, std::move(watch));
        return Fail(Error::InvalidState,
                    "The Behavior Session closed while the Watch was opening.");
    }
    const std::uintptr_t id = NextId();
    if (!id) {
        watch->Close();
        QueueWatch(session.OwnerId, session.OwnerGeneration, std::move(watch));
        return Fail(Error::InvalidState, "Behavior Watch ids are exhausted.");
    }
    m_Watches.emplace(
        id, OwnedWatch{id, session.Id, session.OwnerId,
                       session.OwnerGeneration, std::move(watch)});
    watchId = id;
    return {};
}

void Sessions::CloseWatch(std::uintptr_t watchId) {
    if (!watchId || !Ready())
        return;
    auto watch = m_Watches.find(watchId);
    if (watch == m_Watches.end())
        return;
    QueueWatch(std::move(watch->second.OwnerId), watch->second.OwnerGeneration,
               std::move(watch->second.Value));
    m_Watches.erase(watch);
}

Status Sessions::ReadWatch(std::uintptr_t watchId, WatchInfo &info) const {
    info = {};
    Status ready = Ready();
    if (!ready)
        return ready;
    const auto watch = m_Watches.find(watchId);
    if (watch == m_Watches.end())
        return Fail(Error::InvalidState,
                    "The Behavior Watch handle is stale or closed.");
    info = watch->second.Value->Read();
    return {};
}

std::shared_ptr<FrameStore> Sessions::Frames(std::uintptr_t runId) const {
    if (!Ready())
        return nullptr;
    const std::shared_ptr<const Run> run = FindRun(runId);
    return run ? run->Frames : nullptr;
}

CKBehavior *Sessions::Block(std::uintptr_t runId) const {
    if (!Ready())
        return nullptr;
    const std::shared_ptr<const Run> run = FindRun(runId);
    return run ? run->Block.Get() : nullptr;
}

void Sessions::CloseRun(std::uintptr_t runId) {
    if (!runId || !Ready())
        return;
    auto run = m_Runs.find(runId);
    if (run == m_Runs.end())
        return;
    QueueClose(std::move(run->second));
    m_Runs.erase(run);
}

void Sessions::ProcessFrame() {
    if (std::this_thread::get_id() != m_Thread || m_ProcessingFrame)
        return;
    m_ProcessingFrame = true;
    struct FrameEnd final {
        bool &Processing;
        ~FrameEnd() { Processing = false; }
    } frameEnd{m_ProcessingFrame};

    const std::uint64_t frame = ++m_Frame;
    bool runsClosed = false;
    if (m_Catalog && m_Catalog->TracksRetirement()) {
        for (auto &[id, run] : m_Runs) {
            (void) id;
            if (!run || !run->Block ||
                (run->Info.State == RunState::Failed &&
                 run->Info.LastStatus.Code != Error::None)) {
                continue;
            }
            Status provider = m_Catalog->Current(run->Info.Prototype);
            if (provider)
                continue;
            run->Info.State = RunState::Failed;
            run->Info.LastStatus = std::move(provider);
            run->Block.Reset();
            runsClosed = true;
        }
    }
    runsClosed = CloseQueuedRuns() || runsClosed;
    m_FrameWatches.clear();
    m_FrameWatches.reserve(m_Watches.size());
    for (const auto &[id, watch] : m_Watches)
        m_FrameWatches.emplace_back(id, watch.Value);
    if (runsClosed)
        m_Runtime.ClosePending();
    m_WatchReadings.BeginFrame(frame);

    for (const auto &[id, watch] : m_FrameWatches) {
        // The frame snapshot keeps the Watch alive. CloseWatch closes its
        // admission before removing the handle, so a callback may close any
        // later Watch without requiring another handle-table lookup here.
        if (!watch->IsOpen())
            continue;
        Status status = watch->Poll(frame, m_WatchReadings);
        if (!status) {
            // Failure remains readable through the Watch handle, but its
            // callback belongs to the Mod and must retire at this safe point.
            (void) watch->RetireAtSafePoint();
            continue;
        }
        if (!watch->IsOpen()) {
            const auto current = m_Watches.find(id);
            if (current != m_Watches.end() &&
                current->second.Value == watch) {
                QueueWatch(std::move(current->second.OwnerId),
                           current->second.OwnerGeneration,
                           std::move(current->second.Value));
                m_Watches.erase(current);
            }
        }
    }
    m_FrameWatches.clear();
    if (m_WatchesDeleted) {
        m_WatchesDeleted = false;
        for (auto &[id, watch] : m_Watches) {
            if (watch.Value && !watch.Value->IsOpen())
                (void) watch.Value->RetireAtSafePoint();
        }
    }
    CollectWatches();
    // Watch callbacks and callback Release functions can close Runs. Their
    // handles stop accepting calls immediately; submit the native close at
    // this same safe point.
    if (CloseQueuedRuns())
        m_Runtime.ClosePending();
}

void Sessions::ResetWorld() {
    if (std::this_thread::get_id() != m_Thread)
        return;
    RetireWorldHandles();
    // World-bound handles are no longer callable before RESET, DETACH, and
    // DELETE enter author code. Runtime then upgrades every pending ordinary
    // close to a world reset and drains all remaining Behavior instances.
    m_Runtime.ResetWorld();
    if (m_Graph)
        m_Graph->ResetWorld();
}

void Sessions::ObjectsToBeDeleted(const CK_ID *ids, int count) {
    if (std::this_thread::get_id() != m_Thread)
        return;
    if (m_Graph)
        m_Graph->ObjectsToBeDeleted(ids, count);
    // Deletion is no safe point for author Release code. A Watch that loses
    // its target fails now, stays readable through its handle, and retires
    // its callback at the end of the next Poll.
    for (auto &[id, watch] : m_Watches) {
        if (watch.Value && watch.Value->TargetDeleted(ids, count))
            m_WatchesDeleted = true;
    }
}

void Sessions::RetireWorldHandles() {
    for (auto &[id, run] : m_Runs)
        QueueClose(std::move(run));
    m_Runs.clear();
    for (auto &[id, watch] : m_Watches)
        QueueWatch(std::move(watch.OwnerId), watch.OwnerGeneration,
                   std::move(watch.Value));
    m_Watches.clear();
    (void) CloseQueuedRuns();
    CollectWatches();
}

Status Sessions::Ready() const {
    return std::this_thread::get_id() == m_Thread
        ? Status{}
        : Fail(Error::WrongThread,
               "Behavior authoring is only available on the game thread.");
}

std::uintptr_t Sessions::NextId() {
    if (m_NextId == 0 || m_NextId ==
            (std::numeric_limits<std::uintptr_t>::max)()) {
        return 0;
    }
    return m_NextId++;
}

Sessions::Session *Sessions::FindSession(std::uintptr_t sessionId) {
    const auto session = m_Sessions.find(sessionId);
    return session == m_Sessions.end() ? nullptr : &session->second;
}

const Sessions::Session *Sessions::FindSession(std::uintptr_t sessionId) const {
    const auto session = m_Sessions.find(sessionId);
    return session == m_Sessions.end() ? nullptr : &session->second;
}

std::shared_ptr<Sessions::Run> Sessions::FindRun(std::uintptr_t runId) {
    const auto run = m_Runs.find(runId);
    return run == m_Runs.end() ? nullptr : run->second;
}

std::shared_ptr<const Sessions::Run> Sessions::FindRun(
    std::uintptr_t runId) const {
    const auto run = m_Runs.find(runId);
    return run == m_Runs.end() ? nullptr : run->second;
}

bool Sessions::SessionIsActive(const Session &session) const {
    const auto owner = m_Owners.find(session.OwnerId);
    return owner != m_Owners.end() && owner->second.State == OwnerState::Active &&
           owner->second.Generation == session.OwnerGeneration;
}

OpenRun Sessions::AddRun(const Session &session, RunKind kind,
                          Instance block, RunResult result,
                          DetachedCompatibility compatibility,
                          PrototypeRef prototype) {
    std::shared_ptr<FrameStore> frames = m_Runtime.Frames(block);
    const bool nativeExecuted = frames && !frames->Empty();
    if (!result && !nativeExecuted) {
        block.Reset();
        m_Runtime.ClosePending();
        return {std::move(result.Detail), 0, {}};
    }

    auto run = std::make_shared<Run>();
    run->SessionId = session.Id;
    run->OwnerId = session.OwnerId;
    run->OwnerGeneration = session.OwnerGeneration;
    run->Info.Kind = kind;
    run->Info.State = result.State;
    run->Info.LastStatus = result.Detail;
    run->Info.Detached = compatibility;
    run->Info.Prototype = prototype;
    run->Block = std::move(block);
    run->Frames = std::move(frames);

    const Session *current = FindSession(session.Id);
    const bool sessionClosed = !current ||
        current->OwnerGeneration != session.OwnerGeneration ||
        !SessionIsActive(*current);
    const std::uintptr_t id = sessionClosed ? 0 : NextId();
    const bool exhausted = !sessionClosed && id == 0;
    if (!sessionClosed && !exhausted) {
        run->Id = id;
        const auto [stored, inserted] = m_Runs.emplace(id, run);
        if (inserted)
            return {Status{}, id, stored->second->Info};
    }

    run->Block.Reset();
    m_Runtime.ClosePending();
    if (sessionClosed) {
        return {Fail(Error::InvalidState,
                     "The Behavior Session closed while the Run was opening."),
                0, {}};
    }
    if (exhausted)
        return {Fail(Error::InvalidState, "Behavior Run ids are exhausted."), 0, {}};
    return {Fail(Error::InvalidState, "Behavior Run id collision."), 0, {}};
}

void Sessions::QueueClose(std::shared_ptr<Run> run) {
    if (run)
        m_CloseQueue.push_back(std::move(run));
}

bool Sessions::CloseQueuedRuns() {
    const bool closed = !m_CloseQueue.empty();
    for (const std::shared_ptr<Run> &run : m_CloseQueue) {
        if (run)
            run->Block.Reset();
    }
    m_CloseQueue.clear();
    return closed;
}

void Sessions::CloseOwner(const std::string &ownerId,
                           std::uint64_t generation) {
    auto owner = m_Owners.find(ownerId);
    if (owner == m_Owners.end() || owner->second.Generation != generation)
        return;
    owner->second.State = OwnerState::Retiring;
    for (auto run = m_Runs.begin(); run != m_Runs.end();) {
        if (run->second->OwnerId != ownerId ||
            run->second->OwnerGeneration != generation) {
            ++run;
            continue;
        }
        QueueClose(std::move(run->second));
        run = m_Runs.erase(run);
    }
    for (auto session = m_Sessions.begin(); session != m_Sessions.end();) {
        if (session->second.OwnerId == ownerId &&
            session->second.OwnerGeneration == generation) {
            session->second.Admission->Close();
            session = m_Sessions.erase(session);
        } else
            ++session;
    }
    for (auto watch = m_Watches.begin(); watch != m_Watches.end();) {
        if (watch->second.OwnerId != ownerId ||
            watch->second.OwnerGeneration != generation) {
            ++watch;
            continue;
        }
        QueueWatch(std::move(watch->second.OwnerId),
                   watch->second.OwnerGeneration,
                   std::move(watch->second.Value));
        watch = m_Watches.erase(watch);
    }
    owner->second.State = OwnerState::Draining;
    (void) CloseQueuedRuns();
}

Status Sessions::DrainOwner(const std::string &ownerId,
                            std::uint64_t generation) {
    CollectWatches();
    m_Runtime.ClosePending();
    for (const ClosingWatch &closing : m_ClosingWatches) {
        if (closing.OwnerId == ownerId && closing.OwnerGeneration == generation) {
            return Fail(Error::Busy,
                        "Behavior watches for this owner are still closing.");
        }
    }
    auto owner = m_Owners.find(ownerId);
    if (owner != m_Owners.end() && owner->second.Generation == generation &&
        owner->second.State == OwnerState::Draining) {
        owner->second.State = OwnerState::Released;
    }
    return {};
}

void Sessions::QueueWatch(std::string ownerId, std::uint64_t generation,
                          std::shared_ptr<Watch> watch) {
    if (!watch)
        return;
    watch->Close();
    m_ClosingWatches.push_back(
        {std::move(ownerId), generation, std::move(watch)});
}

void Sessions::CollectWatches() {
    std::vector<ClosingWatch> pending;
    pending.swap(m_ClosingWatches);
    while (!pending.empty()) {
        std::vector<ClosingWatch> waiting;
        waiting.reserve(pending.size());
        for (ClosingWatch &closing : pending) {
            if (closing.Value && !closing.Value->RetireAtSafePoint())
                waiting.push_back(std::move(closing));
        }
        std::vector<ClosingWatch> discovered;
        discovered.swap(m_ClosingWatches);
        m_ClosingWatches.insert(m_ClosingWatches.end(),
                                std::make_move_iterator(waiting.begin()),
                                std::make_move_iterator(waiting.end()));
        pending = std::move(discovered);
    }
}

} // namespace BML::Behavior::Internal
