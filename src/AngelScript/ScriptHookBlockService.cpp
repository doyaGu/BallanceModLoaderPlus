#include "ScriptHookBlockService.h"

#include <algorithm>
#include <list>
#include <memory>
#include <new>
#include <utility>

#include <angelscript.h>

#include "Api/ObjectRefs.h"
#include "Behavior/World.h"
#include "ScriptBehavior.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "Loader/ModContext.h"

namespace BML {

// Script handles and the graph hold weak references. Only the service and
// in-flight callbacks keep an entry (and its AngelScript delegate) alive.
struct ScriptHookBlockEntry {
    ScriptHookBlockEntry(const std::shared_ptr<ScriptHookBlockServiceState> &state,
                         asIScriptFunction *callback)
        : State(state), Function(callback) { Function->AddRef(); }
    ~ScriptHookBlockEntry() { Function->Release(); }

    std::weak_ptr<ScriptHookBlockServiceState> State;
    asIScriptFunction *Function;
    std::string Name;
    BML_ObjectRef OwnerScript{};
    BML_ObjectRef Block{};
    Patch Placement;
    bool Inserted = false;
    bool Enabled = true;
    bool AutoActivateOutputs = true;
    bool Retiring = false;
};

namespace {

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
    std::list<std::shared_ptr<ScriptHookBlockEntry>> Entries;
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

static void InvokeHook(const std::weak_ptr<ScriptHookBlockEntry> &weak, HookContext &source) {
    auto entry = weak.lock();
    auto state = entry ? entry->State.lock() : nullptr;
    if (!state || !state->Active || entry->Retiring) {
        (void)source.ActivateAllOutputs();
        return;
    }
    auto *block = ResolveBehavior(state, entry->Block);
    if (!block)
        return;
    if (!entry->Enabled || !state->ContextView ||
        (state->Owner && !state->Owner->CanDispatchScriptServiceCallback())) {
        if (entry->AutoActivateOutputs)
            (void)source.ActivateAllOutputs();
        return;
    }

    ScriptHookBlockEventView event(block, ResolveBehavior(state, entry->OwnerScript), source);
    HookBlockFunctionCallArgs args = {state->ContextView, &event, CKBR_OK};
    ScriptFunctionCall call;
    call.Function = entry->Function;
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
        // The old script API splices into game flow. Pass this activation
        // even in manual mode, then bypass the callback until removal.
        (void)source.ActivateAllOutputs();
        entry->Retiring = true;
        if (state->Owner)
            state->Owner->SetLoadFailure(diagnostic);
        return;
    }

    if (entry->AutoActivateOutputs)
        (void)source.ActivateAllOutputs();
    if ((args.Result & CKBR_ACTIVATENEXTFRAME) != 0 && !(args.Result & CKBR_GENERICERROR))
        block->Activate(TRUE);
}

static ScriptHookBlockRef *CreateHookBlockEntry(
    std::shared_ptr<ScriptHookBlockServiceState> state,
    CKBehavior *ownerScript,
    asIScriptFunction *callback,
    const std::string &name,
    int inputCount,
    int outputCount, CKBehavior *source = nullptr, CKBehavior *target = nullptr,
    int sourceOutput = -1, int targetInput = -1) try {
    if (!state || !state->Active || !state->Owner || !ownerScript || !callback)
        return nullptr;

    if (!IsHookBlockCallbackSignature(callback)) {
        RecordHookBlockDiagnostic(state, "HookBlock registration requires BML::HookBlockCallback.");
        return nullptr;
    }
    if (!state->BehaviorService || !state->BehaviorService->Handle())
        return nullptr;

    auto entry = std::make_shared<ScriptHookBlockEntry>(state, callback);
    const auto id = state->NextId++;
    entry->Name = name.empty() ? DefaultHookBlockName(id) : name;
    auto service = Context(state->BehaviorService->Handle()).Behavior();
    entry->OwnerScript = state->Context->ObjectRefs().Issue(ownerScript);
    auto snapshot = service.Inspect(entry->OwnerScript);
    if (!snapshot) {
        RecordHookBlockDiagnostic(state, "Cannot inspect HookBlock script.");
        return nullptr;
    }
    auto edit = snapshot->Edit();
    auto node = edit.CreateHook(entry->Name, std::max(1, inputCount), std::max(1, outputCount),
                                [weak = std::weak_ptr(entry)](HookContext &frame) { InvokeHook(weak, frame); });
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
    auto ref = std::make_unique<ScriptHookBlockRef>(entry);
    entry->Placement = std::move(*patch);
    state->Entries.push_back(std::move(entry));
    return ref.release();
} catch (const std::bad_alloc &) {
    RecordHookBlockDiagnostic(state, "Unable to create HookBlock entry.");
    return nullptr;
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

std::shared_ptr<ScriptHookBlockEntry> ScriptHookBlockRef::Resolve() const {
    auto entry = m_Entry.lock();
    auto state = entry ? entry->State.lock() : nullptr;
    return state && state->Active && !entry->Retiring ? entry : nullptr;
}

void ScriptHookBlockRef::AddRef() { ++m_RefCount; }
void ScriptHookBlockRef::Release() {
    if (--m_RefCount == 0)
        delete this;
}

bool ScriptHookBlockRef::IsValid() const {
    return Resolve() != nullptr;
}

bool ScriptHookBlockRef::IsInstalled() const {
    auto entry = Resolve();
    return entry && entry->Inserted && entry->Placement.IsValid();
}

bool ScriptHookBlockRef::IsEnabled() const {
    auto entry = Resolve();
    return entry && entry->Enabled;
}

bool ScriptHookBlockRef::SetEnabled(bool enabled) {
    auto entry = Resolve();
    if (!entry)
        return false;
    entry->Enabled = enabled;
    return true;
}

bool ScriptHookBlockRef::GetAutoActivateOutputs() const {
    auto entry = Resolve();
    return entry && entry->AutoActivateOutputs;
}

bool ScriptHookBlockRef::SetAutoActivateOutputs(bool enabled) {
    auto entry = Resolve();
    if (!entry)
        return false;
    entry->AutoActivateOutputs = enabled;
    return true;
}

int ScriptHookBlockRef::GetBlockId() const {
    auto *block = BorrowBlock();
    return block ? static_cast<int>(block->GetID()) : 0;
}

std::string ScriptHookBlockRef::GetName() const {
    auto entry = Resolve();
    return entry ? entry->Name : std::string();
}

CKBehavior *ScriptHookBlockRef::BorrowBlock() const {
    auto entry = Resolve();
    return entry ? ResolveBehavior(entry->State.lock(), entry->Block) : nullptr;
}

CKBehavior *ScriptHookBlockRef::BorrowOwnerScript() const {
    auto entry = Resolve();
    return entry ? ResolveBehavior(entry->State.lock(), entry->OwnerScript) : nullptr;
}

bool ScriptHookBlockRef::Uninstall() {
    auto entry = m_Entry.lock();
    if (!entry)
        return false;
    entry->Retiring = true;
    return true;
}

ScriptHookBlockService::~ScriptHookBlockService() { Release(); }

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
    return CreateHookBlockEntry(m_State, ownerScript, callback, name, inputCount, outputCount);
}

ScriptHookBlockRef *ScriptHookBlockService::InsertAfter(CKBehavior *ownerScript,
                                                        CKBehavior *source,
                                                        asIScriptFunction *callback,
                                                        const std::string &name,
                                                        int sourceOutput,
                                                        int targetInput) {
    if (!m_State || !source)
        return nullptr;
    return CreateHookBlockEntry(m_State, ownerScript, callback, name, 1, 1,
                                source, nullptr, sourceOutput, targetInput);
}

ScriptHookBlockRef *ScriptHookBlockService::InsertBefore(CKBehavior *ownerScript,
                                                         CKBehavior *target,
                                                         asIScriptFunction *callback,
                                                         const std::string &name,
                                                         int sourceOutput,
                                                         int targetInput) {
    if (!m_State || !target)
        return nullptr;
    return CreateHookBlockEntry(m_State, ownerScript, callback, name, 1, 1,
                                nullptr, target, sourceOutput, targetInput);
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
    return CreateHookBlockEntry(m_State, ownerScript, callback, name, 1, 1,
                                source, target, sourceOutput, targetInput);
}

void ScriptHookBlockService::Release(ScriptDiagnostic *) {
    if (auto state = std::exchange(m_State, {})) {
        state->Active = false;
        state->Entries.clear();
    }
}

void ScriptHookBlockService::ProcessFrame() {
    // Releasing the Patch requests close. The graph runtime alone retries
    // deferred restoration, including when the script is already gone.
    if (auto state = m_State)
        state->Entries.remove_if([](const auto &entry) {
            return entry->Retiring || !entry->Placement.IsValid();
        });
}

std::size_t ScriptHookBlockService::GetActiveCount() const {
    if (!m_State || !m_State->Active)
        return 0;
    return static_cast<std::size_t>(std::count_if(
        m_State->Entries.begin(), m_State->Entries.end(),
        [](const auto &entry) {
            return !entry->Retiring;
        }));
}

} // namespace BML
