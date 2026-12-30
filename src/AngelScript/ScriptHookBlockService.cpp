#include "ScriptHookBlockService.h"

#include <algorithm>
#include <memory>
#include <new>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <angelscript.h>

#include "Api/ObjectRefs.h"
#include "Behavior/World.h"
#include "ScriptBehavior.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "Loader/ModContext.h"

namespace BML {

namespace {

struct ScriptHookBlockEntry {
    unsigned int Id = 0;
    unsigned int Generation = 0;
    std::string Name;
    BML_ObjectRef OwnerScript{};
    BML_ObjectRef Block{};
    Patch Placement;
    bool Inserted = false;
    bool Enabled = true;
    bool AutoActivateOutputs = true;
    bool Retiring = false;
};

static bool IsIndexInRange(int index, int count) {
    return index >= 0 && index < count;
}

static std::string DefaultHookBlockName(unsigned int id) {
    return std::string("BML Script Hook ") + std::to_string(id);
}

static bool IsHookBlockCallbackSignature(asIScriptFunction *callback) {
    const ScriptFunctionParam params[] = {
        {"BML::ModContext", asTM_INREF | asTM_CONST},
        {"BML::HookBlockEvent", asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_INT32, params, 2);
}

struct HookBlockFunctionCallArgs {
    ScriptModContextView *ContextView = nullptr;
    ScriptHookBlockEventView *Event = nullptr;
    int Result = CKBR_OK;
};

static int WriteHookBlockArgs(asIScriptContext *context, void *userdata) {
    auto *args = static_cast<HookBlockFunctionCallArgs *>(userdata);
    int code = context->SetArgObject(0, args ? args->ContextView : nullptr);
    if (code >= 0)
        code = context->SetArgObject(1, args ? args->Event : nullptr);
    return code;
}

static int ReadHookBlockResult(asIScriptContext *context, void *userdata) {
    auto *args = static_cast<HookBlockFunctionCallArgs *>(userdata);
    if (!context || !args)
        return asERROR;
    args->Result = static_cast<int>(context->GetReturnDWord());
    return asSUCCESS;
}

} // namespace

class ScriptHookBlockServiceState {
public:
    ModContext *Context = nullptr;
    ScriptMod *Owner = nullptr;
    ScriptModContextView *ContextView = nullptr;
    const ScriptBehaviorService *BehaviorService = nullptr;
    bool Active = false;
    unsigned int NextId = 1;
    unsigned int NextGeneration = 1;
    std::unordered_map<unsigned int, std::unique_ptr<ScriptHookBlockEntry>> Entries;
    std::vector<std::pair<unsigned int, unsigned int>> Retirements;
};

namespace {

static void RecordHookBlockDiagnostic(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                                      const std::string &message) {
    if (state && state->Owner)
        state->Owner->RecordScriptDiagnostic(MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime, message));
}

static CKBehavior *ResolveBehavior(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                                   BML_ObjectRef reference) {
    if (!state || !state->Context || !reference.Domain)
        return nullptr;
    CKObject *object = state->Context->ObjectRefs().Resolve(reference);
    return object && CKIsChildClassOf(object, CKCID_BEHAVIOR)
        ? static_cast<CKBehavior *>(object) : nullptr;
}

// Logical snapshots retain CK's link order, excluding transparent Hook BBs.
// Match the exact CK endpoints supplied through the existing script API.
static LinkView FindEdge(const GraphSnapshot &snapshot, CKBehavior *owner, CKBehavior *source,
                         CKBehavior *target, int sourceOutput, int targetInput) {
    const auto links = snapshot.Links();
    size_t index = 0;
    for (int i = 0; i < owner->GetSubBehaviorLinkCount(); ++i) {
        GraphDetail::Edge edge{};
        if (!GraphRuntime::Api()->Endpoints(owner->GetSubBehaviorLink(i), &edge))
            continue;
        if (index >= links.size())
            break;
        auto *from = edge.from->GetOwner();
        auto *to = edge.to->GetOwner();
        if ((!source || from == source) && (!target || to == target) &&
            (sourceOutput < 0 || (IsIndexInRange(sourceOutput, from->GetOutputCount()) &&
                                  from->GetOutput(sourceOutput) == edge.from)) &&
            (targetInput < 0 || (IsIndexInRange(targetInput, to->GetInputCount()) &&
                                 to->GetInput(targetInput) == edge.to)))
            return links[index];
        ++index;
    }
    return {};
}

static bool CloseHookBlock(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                           ScriptHookBlockEntry &entry) {
    if (!entry.Placement.IsValid())
        return true;
    auto closed = entry.Placement.Close();
    if (!closed && !GraphRuntime::RestorePending(closed.Code()))
        RecordHookBlockDiagnostic(state, "Cannot restore HookBlock patch.");
    return closed || !entry.Placement.IsValid();
}

static ScriptHookBlockEntry *FindHookBlockEntry(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                                               unsigned int id,
                                               unsigned int generation) {
    if (!state)
        return nullptr;
    auto it = state->Entries.find(id);
    if (it == state->Entries.end() || !it->second || it->second->Generation != generation)
        return nullptr;
    return it->second.get();
}

static bool RetireHookBlockEntry(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                                 unsigned int id,
                                 unsigned int generation) {
    ScriptHookBlockEntry *entry = FindHookBlockEntry(state, id, generation);
    if (!entry)
        return false;
    if (entry->Retiring)
        return true;
    entry->Retiring = true;
    entry->Enabled = false;
    state->Retirements.emplace_back(id, generation);
    return true;
}

static void ProcessHookBlockRetirements(
    const std::shared_ptr<ScriptHookBlockServiceState> &state) {
    if (!state || state->Retirements.empty())
        return;
    std::vector<std::pair<unsigned int, unsigned int>> retirements;
    retirements.swap(state->Retirements);
    for (const auto &[id, generation] : retirements) {
        auto it = state->Entries.find(id);
        if (it == state->Entries.end() || !it->second ||
            it->second->Generation != generation) {
            continue;
        }
        if (CloseHookBlock(state, *it->second))
            state->Entries.erase(it);
        else
            state->Retirements.emplace_back(id, generation);
    }
}

static void ProcessHookBlockPlacements(const std::shared_ptr<ScriptHookBlockServiceState> &state) {
    if (!state || !state->Active)
        return;

    for (const auto &[id, owned] : state->Entries) {
        if (owned && !owned->Retiring && !owned->Placement.IsValid())
            (void) RetireHookBlockEntry(state, id, owned->Generation);
    }
}

static void RetireUnregisteredHookBlock(
    const std::shared_ptr<ScriptHookBlockServiceState> &state,
    std::unique_ptr<ScriptHookBlockEntry> entry) {
    if (!state || !entry)
        return;

    const unsigned int id = entry->Id;
    const unsigned int generation = entry->Generation;
    entry->Enabled = false;
    entry->Retiring = true;
    state->Entries.emplace(id, std::move(entry));
    state->Retirements.emplace_back(id, generation);
    ProcessHookBlockRetirements(state);
}

static ScriptHookBlockEntry *ResolveHookBlockEntry(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                                                  unsigned int id,
                                                  unsigned int generation) {
    if (!state || !state->Active)
        return nullptr;
    ScriptHookBlockEntry *entry = FindHookBlockEntry(state, id, generation);
    return entry && !entry->Retiring ? entry : nullptr;
}

// The script callback of one entry. The Loader holds it for as long as the
// Hook Block may run, which can outlive the entry, so it names the entry by
// id and generation instead of pointing at it.
class ScriptHookBlockFunction final {
public:
    ScriptHookBlockFunction(std::weak_ptr<ScriptHookBlockServiceState> state,
                            unsigned int id, unsigned int generation,
                            asIScriptFunction *function)
        : m_State(std::move(state)), m_Id(id), m_Generation(generation),
          m_Function(function) {
        if (m_Function)
            m_Function->AddRef();
    }
    ~ScriptHookBlockFunction() {
        if (m_Function)
            m_Function->Release();
    }
    ScriptHookBlockFunction(const ScriptHookBlockFunction &) = delete;
    ScriptHookBlockFunction &operator=(const ScriptHookBlockFunction &) = delete;

    // The Block leaves its Outs to this callback, which activates them as the
    // entry's Auto Activate Outputs setting says. A retiring or released entry
    // passes the activation through without running the script.
    void Invoke(HookContext &source) {
        auto state = m_State.lock();
        auto *entry = ResolveHookBlockEntry(state, m_Id, m_Generation);
        if (!entry) {
            (void)source.ActivateAllOutputs();
            return;
        }
        auto *block = ResolveBehavior(state, entry->Block);
        if (!block)
            return;
        bool activate = entry->AutoActivateOutputs;
        if (!entry->Enabled || !m_Function || !state->ContextView ||
            (state->Owner && !state->Owner->CanDispatchScriptServiceCallback())) {
            if (activate)
                (void)source.ActivateAllOutputs();
            return;
        }

        ScriptHookBlockEventView event(block, ResolveBehavior(state, entry->OwnerScript), source);
        HookBlockFunctionCallArgs args = {state->ContextView, &event, CKBR_OK};
        ScriptFunctionCall call;
        call.Function = m_Function;
        call.Owner = state->Owner;
        call.Phase = ScriptDiagnosticPhase::Callback;
        call.FailurePrefix = "HookBlock callback failed";
        call.InvalidStateMessage = "HookBlock callback has invalid runtime state.";
        call.ContextFailureMessage = "Unable to create AngelScript context for HookBlock callback.";
        call.SuspendedMessage = "script HookBlock callback suspended";
        call.WriteArgs = WriteHookBlockArgs;
        call.ReadResult = ReadHookBlockResult;
        call.UserData = &args;

        ScriptDiagnostic diagnostic;
        const bool ok = ExecuteScriptFunction(call, diagnostic);
        event.Expire();
        if (!ok) {
            // A faulted callback closes this Hook Block's admission, and the
            // Block passes every later activation through.
            if (ScriptHookBlockEntry *failed = FindHookBlockEntry(state, m_Id, m_Generation))
                failed->Enabled = false;
            if (state->Owner)
                state->Owner->SetLoadFailure(diagnostic);
            return;
        }

        // The callback may have changed the setting or retired the entry.
        if (ScriptHookBlockEntry *current = FindHookBlockEntry(state, m_Id, m_Generation))
            activate = current->AutoActivateOutputs;
        if (activate)
            (void)source.ActivateAllOutputs();
        if ((args.Result & CKBR_ACTIVATENEXTFRAME) != 0 && !(args.Result & CKBR_GENERICERROR))
            block->Activate(TRUE);
    }

private:
    std::weak_ptr<ScriptHookBlockServiceState> m_State;
    unsigned int m_Id = 0;
    unsigned int m_Generation = 0;
    asIScriptFunction *m_Function = nullptr;
};

static ScriptHookBlockRef *RegisterHookBlockEntry(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                                                  std::unique_ptr<ScriptHookBlockEntry> entry) {
    if (!state || !entry)
        return nullptr;
    const unsigned int id = entry->Id;
    const unsigned int generation = entry->Generation;
    ScriptHookBlockRef *ref = new (std::nothrow) ScriptHookBlockRef(state, id, generation);
    if (!ref) {
        RetireUnregisteredHookBlock(state, std::move(entry));
        RecordHookBlockDiagnostic(state, "Unable to create HookBlock reference.");
        return nullptr;
    }
    state->Entries.emplace(id, std::move(entry));
    return ref;
}

static std::unique_ptr<ScriptHookBlockEntry> CreateHookBlockEntry(
    const std::shared_ptr<ScriptHookBlockServiceState> &state,
    CKBehavior *ownerScript,
    asIScriptFunction *callback,
    const std::string &name,
    int inputCount,
    int outputCount, CKBehavior *source = nullptr, CKBehavior *target = nullptr,
    int sourceOutput = -1, int targetInput = -1) {
    if (!state || !state->Active || !state->Owner || !ownerScript || !callback)
        return nullptr;

    if (!IsHookBlockCallbackSignature(callback)) {
        RecordHookBlockDiagnostic(state, "HookBlock registration requires BML::HookBlockCallback.");
        return nullptr;
    }
    if (!state->BehaviorService || !state->BehaviorService->Handle())
        return nullptr;

    std::unique_ptr<ScriptHookBlockEntry> entry(new (std::nothrow) ScriptHookBlockEntry());
    if (!entry) {
        RecordHookBlockDiagnostic(state, "Unable to create HookBlock entry.");
        return nullptr;
    }
    entry->Id = state->NextId++;
    entry->Generation = state->NextGeneration++;
    entry->Name = name.empty() ? DefaultHookBlockName(entry->Id) : name;

    std::shared_ptr<ScriptHookBlockFunction> function;
    try {
        function = std::make_shared<ScriptHookBlockFunction>(
            state, entry->Id, entry->Generation, callback);
    } catch (const std::bad_alloc &) {
        RecordHookBlockDiagnostic(state, "HookBlock callback binding failed.");
        return nullptr;
    }
    auto service = Context(state->BehaviorService->Handle()).Behavior();
    entry->OwnerScript = state->Context->ObjectRefs().Issue(ownerScript);
    auto snapshot = service.Inspect(entry->OwnerScript);
    if (!snapshot) {
        RecordHookBlockDiagnostic(state, "Cannot inspect HookBlock script.");
        return nullptr;
    }
    auto edit = snapshot->Edit();
    auto node = edit.CreateHook(entry->Name, std::max(1, inputCount), std::max(1, outputCount),
                                [function](HookContext &frame) { function->Invoke(frame); });
    if (source || target) {
        auto link = FindEdge(*snapshot, ownerScript, source, target, sourceOutput, targetInput);
        if (!link.IsValid()) {
            RecordHookBlockDiagnostic(state, "Cannot find requested HookBlock link.");
            return nullptr;
        }
        edit.Insert(link, node);
        entry->Inserted = true;
    }
    auto patch = service.Commit(edit, entry->Name);
    if (!patch) {
        RecordHookBlockDiagnostic(state, "Cannot commit HookBlock patch.");
        return nullptr;
    }
    auto live = patch->Resolve(node);
    auto *block = live ? GraphRuntime::Native(*live) : nullptr;
    entry->Block = state->Context->ObjectRefs().Issue(block);
    if (!entry->Block.Domain) {
        RecordHookBlockDiagnostic(state, "Cannot resolve created HookBlock.");
        return nullptr;
    }
    entry->Placement = std::move(*patch);
    return entry;
}

} // namespace

ScriptHookBlockEventView::ScriptHookBlockEventView(CKBehavior *block, CKBehavior *ownerScript,
                                                   HookContext &frame)
    : m_Block(block), m_OwnerScript(ownerScript), m_DeltaTime(frame.DeltaTime()),
      m_Frame(std::make_shared<HookContext *>(&frame)) {}

int ScriptHookBlockEventView::GetBlockId() const {
    return IsValid() ? static_cast<int>(m_Block->GetID()) : 0;
}

std::string ScriptHookBlockEventView::GetBlockName() const {
    CKSTRING name = IsValid() ? m_Block->GetName() : nullptr;
    return name ? name : "";
}

int ScriptHookBlockEventView::GetInputCount() const {
    return IsValid() ? m_Block->GetInputCount() : 0;
}

int ScriptHookBlockEventView::GetOutputCount() const {
    return IsValid() ? m_Block->GetOutputCount() : 0;
}

bool ScriptHookBlockEventView::ActivateOutput(int index) const {
    return IsValid() && IsIndexInRange(index, m_Block->GetOutputCount()) &&
           (*m_Frame)->ActivateOutput(index);
}

void ScriptHookBlockEventView::ActivateAllOutputs() const {
    if (IsValid())
        (void)(*m_Frame)->ActivateAllOutputs();
}

ScriptHookBlockRef::ScriptHookBlockRef(std::weak_ptr<ScriptHookBlockServiceState> state,
                                       unsigned int id,
                                       unsigned int generation)
    : m_State(std::move(state)),
      m_Id(id),
      m_Generation(generation) {}

void ScriptHookBlockRef::AddRef() { ++m_RefCount; }
void ScriptHookBlockRef::Release() {
    if (--m_RefCount == 0)
        delete this;
}

bool ScriptHookBlockRef::IsValid() const {
    return ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation) != nullptr;
}

bool ScriptHookBlockRef::IsInstalled() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    return entry && entry->Inserted && entry->Placement.IsValid();
}

bool ScriptHookBlockRef::IsEnabled() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    return entry && entry->Enabled;
}

bool ScriptHookBlockRef::SetEnabled(bool enabled) {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    if (!entry)
        return false;
    entry->Enabled = enabled;
    return true;
}

bool ScriptHookBlockRef::GetAutoActivateOutputs() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    return entry && entry->AutoActivateOutputs;
}

bool ScriptHookBlockRef::SetAutoActivateOutputs(bool enabled) {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    if (!entry)
        return false;
    entry->AutoActivateOutputs = enabled;
    return true;
}

int ScriptHookBlockRef::GetBlockId() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    CKBehavior *block = entry ? ResolveBehavior(m_State.lock(), entry->Block) : nullptr;
    return block ? static_cast<int>(block->GetID()) : 0;
}

std::string ScriptHookBlockRef::GetName() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    return entry ? entry->Name : std::string();
}

CKBehavior *ScriptHookBlockRef::BorrowBlock() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    return entry ? ResolveBehavior(m_State.lock(), entry->Block) : nullptr;
}

CKBehavior *ScriptHookBlockRef::BorrowOwnerScript() const {
    ScriptHookBlockEntry *entry = ResolveHookBlockEntry(m_State.lock(), m_Id, m_Generation);
    return entry ? ResolveBehavior(m_State.lock(), entry->OwnerScript) : nullptr;
}

bool ScriptHookBlockRef::Uninstall() {
    return RetireHookBlockEntry(m_State.lock(), m_Id, m_Generation);
}

ScriptHookBlockService::ScriptHookBlockService()
    : m_State(std::make_shared<ScriptHookBlockServiceState>()) {}

ScriptHookBlockService::~ScriptHookBlockService() {
    try {
        Release(nullptr);
    } catch (...) {
    }
}

bool ScriptHookBlockService::Bind(ModContext *context, ScriptMod *owner, ScriptModContextView *contextView,
                                  const ScriptBehaviorService *behavior) {
    if (!m_State) {
        try {
            m_State = std::make_shared<ScriptHookBlockServiceState>();
        } catch (const std::bad_alloc &) {
            return false;
        }
    }
    m_State->Context = context;
    m_State->Owner = owner;
    m_State->ContextView = contextView;
    m_State->BehaviorService = behavior;
    m_State->Active = true;
    return true;
}

ScriptHookBlockRef *ScriptHookBlockService::Create(CKBehavior *ownerScript,
                                                   asIScriptFunction *callback,
                                                   const std::string &name,
                                                   int inputCount,
                                                   int outputCount) {
    if (!m_State)
        return nullptr;
    std::unique_ptr<ScriptHookBlockEntry> entry = CreateHookBlockEntry(m_State,
                                                                       ownerScript,
                                                                       callback,
                                                                       name,
                                                                       inputCount,
                                                                       outputCount);
    return RegisterHookBlockEntry(m_State, std::move(entry));
}

ScriptHookBlockRef *ScriptHookBlockService::InsertAfter(CKBehavior *ownerScript,
                                                        CKBehavior *source,
                                                        asIScriptFunction *callback,
                                                        const std::string &name,
                                                        int sourceOutput,
                                                        int targetInput) {
    if (!m_State || !source)
        return nullptr;
    auto entry = CreateHookBlockEntry(m_State, ownerScript, callback, name, 1, 1,
                                      source, nullptr, sourceOutput, targetInput);
    return RegisterHookBlockEntry(m_State, std::move(entry));
}

ScriptHookBlockRef *ScriptHookBlockService::InsertBefore(CKBehavior *ownerScript,
                                                         CKBehavior *target,
                                                         asIScriptFunction *callback,
                                                         const std::string &name,
                                                         int sourceOutput,
                                                         int targetInput) {
    if (!m_State || !target)
        return nullptr;
    auto entry = CreateHookBlockEntry(m_State, ownerScript, callback, name, 1, 1,
                                      nullptr, target, sourceOutput, targetInput);
    return RegisterHookBlockEntry(m_State, std::move(entry));
}

ScriptHookBlockRef *ScriptHookBlockService::InsertBetween(CKBehavior *ownerScript,
                                                          CKBehavior *source,
                                                          CKBehavior *target,
                                                          asIScriptFunction *callback,
                                                          const std::string &name,
                                                          int sourceOutput,
                                                          int targetInput) {
    if (!m_State || !source || !target)
        return nullptr;
    auto entry = CreateHookBlockEntry(m_State, ownerScript, callback, name, 1, 1,
                                      source, target, sourceOutput, targetInput);
    return RegisterHookBlockEntry(m_State, std::move(entry));
}

void ScriptHookBlockService::Release(ScriptDiagnostic *) {
    if (!m_State || !m_State->Active)
        return;

    std::shared_ptr<ScriptHookBlockServiceState> releasedState = m_State;
    releasedState->Active = false;
    for (auto &[id, entry] : releasedState->Entries) {
        if (!entry)
            continue;
        entry->Enabled = false;
        entry->Retiring = true;
        releasedState->Retirements.emplace_back(id, entry->Generation);
    }
    ProcessHookBlockRetirements(releasedState);
    if (!releasedState->Entries.empty())
        m_RetiredStates.push_back(std::move(releasedState));
    m_State.reset();
}

void ScriptHookBlockService::ProcessFrame() {
    ProcessHookBlockPlacements(m_State);
    ProcessHookBlockRetirements(m_State);
    for (auto position = m_RetiredStates.begin();
         position != m_RetiredStates.end();) {
        ProcessHookBlockRetirements(*position);
        if ((*position)->Entries.empty())
            position = m_RetiredStates.erase(position);
        else
            ++position;
    }
}

std::size_t ScriptHookBlockService::GetActiveCount() const {
    if (!m_State || !m_State->Active)
        return 0;
    return static_cast<std::size_t>(std::count_if(
        m_State->Entries.begin(), m_State->Entries.end(),
        [](const auto &entry) {
            return entry.second && !entry.second->Retiring;
        }));
}

} // namespace BML
