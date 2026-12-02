#include "ScriptEventService.h"

#include <array>
#include <atomic>
#include <mutex>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "Api/ModApi.h"
#include "BML/Detail/Api.hpp"
#include "Loader/ModContext.h"
#include "ScriptAngelScriptHandle.h"
#include "ScriptDiagnostic.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "ScriptModRuntime.h"

namespace BML {

enum class ScriptCommandPhaseFilter {
    All = 0,
    Pre = 1,
    Post = 2,
};

struct ScriptEventListenerNode {
    std::uint64_t Id = 0;
    std::uint64_t Generation = 0;
    int FilterValue = -1;
    bool Wildcard = false;
    ScriptCommandPhaseFilter CommandFilter = ScriptCommandPhaseFilter::All;
    bool Canceled = false;
    int InFlight = 0;
    asIScriptFunction *Callback = nullptr;
    bool OwnsFunctionRef = false;
    std::shared_ptr<ScriptControlTicket> Ticket;
#ifdef BML_TEST
    std::function<void()> TestCallback;
#endif

    ScriptEventListenerNode() = default;
    ScriptEventListenerNode(const ScriptEventListenerNode &) = delete;
    ScriptEventListenerNode &operator=(const ScriptEventListenerNode &) = delete;

    ~ScriptEventListenerNode() {
        if (OwnsFunctionRef && Callback) {
            Callback->Release();
            Callback = nullptr;
            OwnsFunctionRef = false;
        }
    }
};

struct ScriptEventChannelState {
    int DispatchDepth = 0;
    bool Compacting = false;
    std::vector<std::shared_ptr<ScriptEventListenerNode>> Nodes;
};

class ScriptEventServiceState {
public:
    mutable std::mutex Mutex;
    ModContext *Context = nullptr;
    ScriptMod *Owner = nullptr;
    ScriptModRuntime *Runtime = nullptr;
    ScriptModContextView *ContextView = nullptr;
    bool Active = false;
    bool Accepting = false;
    std::uint64_t NextId = 1;
    std::uint64_t NextGeneration = 1;
    std::array<ScriptEventChannelState, static_cast<size_t>(ScriptEventChannelId::Count)> Channels;
};

static ScriptEventChannelState &ChannelAt(ScriptEventServiceState &state, ScriptEventChannelId id) {
    return state.Channels[static_cast<size_t>(id)];
}

static const ScriptEventChannelState &ChannelAt(const ScriptEventServiceState &state,
                                                ScriptEventChannelId id) {
    return state.Channels[static_cast<size_t>(id)];
}

static std::vector<std::shared_ptr<ScriptEventListenerNode>>
CompactChannelLocked(ScriptEventChannelState &channel) {
    std::vector<std::shared_ptr<ScriptEventListenerNode>> released;
    if (channel.DispatchDepth > 0 || channel.Compacting)
        return released;
    channel.Compacting = true;
    size_t write = 0;
    for (size_t i = 0; i < channel.Nodes.size(); ++i) {
        const auto &node = channel.Nodes[i];
        if (!node || (node->Canceled && node->InFlight == 0)) {
            if (node)
                released.push_back(std::move(channel.Nodes[i]));
        } else {
            if (write != i)
                channel.Nodes[write] = std::move(channel.Nodes[i]);
            ++write;
        }
    }
    channel.Nodes.resize(write);
    channel.Compacting = false;
    return released;
}

static std::shared_ptr<ScriptEventListenerNode>
FindNodeLocked(ScriptEventChannelState &channel, std::uint64_t id, std::uint64_t generation) {
    for (const auto &node : channel.Nodes) {
        if (node && node->Id == id && node->Generation == generation && !node->Canceled)
            return node;
    }
    return nullptr;
}

static int CancelEventNode(const std::shared_ptr<ScriptEventServiceState> &state,
                           ScriptEventChannelId channelId,
                           std::uint64_t id,
                           std::uint64_t generation) {
    if (!state)
        return BML_ERROR_INVALID_HANDLE;

    std::vector<std::shared_ptr<ScriptEventListenerNode>> released;
    std::shared_ptr<ScriptEventListenerNode> target;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active)
            return BML_ERROR_INVALID_HANDLE;
        ScriptEventChannelState &channel = ChannelAt(*state, channelId);
        target = FindNodeLocked(channel, id, generation);
        if (!target)
            return BML_ERROR_INVALID_HANDLE;
        target->Canceled = true;
        if (target->Ticket)
            target->Ticket->Terminal = true;
        released = CompactChannelLocked(channel);
    }
    target.reset();
    released.clear();
    return BML_OK;
}

static bool HasContextAndEventSignature(asIScriptFunction *callback, const char *eventTypeDecl) {
    if (!callback)
        return false;
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
        {eventTypeDecl, asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 2);
}

static bool HasGameEventSignature(asIScriptFunction *callback, bool wildcard) {
    if (!callback)
        return false;
    if (wildcard) {
        const ScriptFunctionParam params[] = {
            {"BML::Context", asTM_INREF | asTM_CONST},
            {"BML::GameEvent", 0},
        };
        return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 2);
    }
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 1);
}

static void RecordEventDiagnostic(const std::shared_ptr<ScriptEventServiceState> &state,
                                  const ScriptDiagnostic &diagnostic,
                                  bool fail) {
    if (!state || !state->Owner)
        return;
    if (fail)
        state->Owner->ReportCallbackFailure(diagnostic);
    else
        state->Owner->RecordScriptDiagnostic(diagnostic);
}

ScriptEventHandle::ScriptEventHandle(std::weak_ptr<ScriptEventServiceState> state,
                                     ScriptEventChannelId channel,
                                     std::uint64_t id,
                                     std::uint64_t generation)
    : m_State(std::move(state)), m_Channel(channel), m_Id(id), m_Generation(generation) {}

void ScriptEventHandle::AddRef() {
    ++m_RefCount;
}

void ScriptEventHandle::Release() {
    if (--m_RefCount == 0)
        delete this;
}

bool ScriptEventHandle::IsValid() const {
    if (!Ticket)
        return false;
    ScriptRuntimeAccess access(*Ticket);
    if (access.Code() != BML_OK)
        return false;
    auto state = m_State.lock();
    if (!state)
        return false;
    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active)
        return false;
    return FindNodeLocked(ChannelAt(*state, m_Channel), m_Id, m_Generation) != nullptr;
}

int ScriptEventHandle::Cancel() try {
    if (!Ticket)
        return BML_ERROR_INVALID_HANDLE;
    ScriptRuntimeAccess access(*Ticket, true);
    if (access.Code() != BML_OK || Ticket->Terminal)
        return access.Code();
    auto state = m_State.lock();
    if (!state)
        return BML_ERROR_INVALID_HANDLE;
    int code = CancelEventNode(state, m_Channel, m_Id, m_Generation);
    if (code == BML_OK)
        Ticket->Terminal = true;
    return code;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

ScriptEventService::ScriptEventService()
    : m_State(std::make_shared<ScriptEventServiceState>()) {}

ScriptEventService::~ScriptEventService() {
    try {
        Release();
    } catch (...) {
    }
}

bool ScriptEventService::Bind(ModContext *context,
                              ScriptMod *owner,
                              ScriptModRuntime *runtime,
                              ScriptModContextView *contextView) {
    Release();
    try {
        m_State = std::make_shared<ScriptEventServiceState>();
    } catch (const std::bad_alloc &) {
        return false;
    }
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    m_State->Context = context;
    m_State->Owner = owner;
    m_State->Runtime = runtime;
    m_State->ContextView = contextView;
    m_State->Active = true;
    m_State->Accepting = true;
    return true;
}

void ScriptEventService::Freeze() {
    std::shared_ptr<ScriptEventServiceState> state = m_State;
    if (!state)
        return;
    std::vector<std::shared_ptr<ScriptEventListenerNode>> released;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Accepting = false;
        for (auto &channel : state->Channels) {
            for (const auto &node : channel.Nodes) {
                if (node) {
                    node->Canceled = true;
                    if (node->Ticket)
                        node->Ticket->Terminal = true;
                }
            }
            if (channel.DispatchDepth == 0 && !channel.Compacting) {
                auto moved = std::move(channel.Nodes);
                channel.Nodes.clear();
                for (auto &node : moved) {
                    if (node && node->InFlight == 0)
                        released.push_back(std::move(node));
                    else if (node)
                        channel.Nodes.push_back(std::move(node));
                }
            }
        }
    }
    released.clear();
}

bool ScriptEventService::Release() {
    std::shared_ptr<ScriptEventServiceState> state = m_State;
    if (!state)
        return true;

    std::vector<std::shared_ptr<ScriptEventListenerNode>> released;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Accepting = false;
        state->Active = false;
        for (auto &channel : state->Channels) {
            for (const auto &node : channel.Nodes) {
                if (node) {
                    node->Canceled = true;
                    if (node->Ticket)
                        node->Ticket->Terminal = true;
                }
            }
            auto moved = std::move(channel.Nodes);
            channel.Nodes.clear();
            for (auto &node : moved) {
                if (node)
                    released.push_back(std::move(node));
            }
        }
        state->Context = nullptr;
        state->Owner = nullptr;
        state->Runtime = nullptr;
        state->ContextView = nullptr;
    }
    released.clear();
    return true;
}

static int SubscribeScriptEvent(const std::shared_ptr<ScriptEventServiceState> &state,
                                ScriptEventChannelId channelId,
                                int filterValue,
                                bool wildcard,
                                ScriptCommandPhaseFilter commandFilter,
                                asIScriptFunction *callback,
                                ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!state)
        return BML_ERROR_INVALID_HANDLE;
    if (!callback)
        return BML_ERROR_INVALID_PARAMETER;

    ModContext *context = nullptr;
    ScriptMod *owner = nullptr;
    std::shared_ptr<ScriptRuntimeScope> authorScope;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Context || !state->Owner)
            return BML_ERROR_INVALID_HANDLE;
        if (!state->Accepting)
            return BML_ERROR_FROZEN;
        context = state->Context;
        owner = state->Owner;
        authorScope = state->ContextView ? state->ContextView->RuntimeScope().lock() : nullptr;
    }

    if (!context->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    if (!Api::AcceptsModWork(*context, owner->Registration()))
        return BML_ERROR_FROZEN;

    auto node = std::make_shared<ScriptEventListenerNode>();
    node->FilterValue = filterValue;
    node->Wildcard = wildcard;
    node->CommandFilter = commandFilter;
    callback->AddRef();
    node->Callback = callback;
    node->OwnsFunctionRef = true;
    node->Ticket = std::make_shared<ScriptControlTicket>(authorScope);

    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Accepting || state->Context != context || state->Owner != owner)
            return state->Active ? BML_ERROR_FROZEN : BML_ERROR_INVALID_HANDLE;
        node->Id = state->NextId++;
        if (state->NextId == 0)
            state->NextId = 1;
        node->Generation = state->NextGeneration++;
        if (state->NextGeneration == 0)
            state->NextGeneration = 1;

        auto *handle =
            new (std::nothrow) ScriptEventHandle(state, channelId, node->Id, node->Generation);
        if (!handle)
            return BML_ERROR_OUT_OF_MEMORY;
        handle->Ticket = node->Ticket;

        ChannelAt(*state, channelId).Nodes.push_back(std::move(node));
        outHandle = handle;
    }
    return BML_OK;
}

int ScriptEventService::On(ScriptGameEvent event,
                             asIScriptFunction *callback,
                             ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (event < 0 || event >= ScriptGameEventCount || !HasGameEventSignature(callback, false))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::GameEvent, static_cast<int>(event),
                                false, ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnAnyGameEvent(asIScriptFunction *callback,
                                         ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasGameEventSignature(callback, true))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::GameEvent, -1, true,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnCheatChanged(asIScriptFunction *callback,
                                         ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CheatEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::CheatChanged, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnLoadObject(asIScriptFunction *callback,
                                       ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::LoadObjectEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::LoadObject, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnLoadScript(asIScriptFunction *callback,
                                       ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::LoadScriptEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::LoadScript, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnCommand(asIScriptFunction *callback, ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CommandEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::Command, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnPreCommand(asIScriptFunction *callback,
                                       ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CommandEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::Command, 0, false,
                                ScriptCommandPhaseFilter::Pre, callback, outHandle);
}

int ScriptEventService::OnPostCommand(asIScriptFunction *callback,
                                        ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::CommandEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::Command, 0, false,
                                ScriptCommandPhaseFilter::Post, callback, outHandle);
}

int ScriptEventService::OnConfigChanged(asIScriptFunction *callback,
                                          ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::ConfigEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::ConfigChanged, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnPhysicalize(asIScriptFunction *callback,
                                        ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::PhysicalizeEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::Physicalize, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

int ScriptEventService::OnUnphysicalize(asIScriptFunction *callback,
                                          ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!HasContextAndEventSignature(callback, "BML::ObjectEvent"))
        return BML_ERROR_INVALID_PARAMETER;
    return SubscribeScriptEvent(m_State, ScriptEventChannelId::Unphysicalize, 0, false,
                                ScriptCommandPhaseFilter::All, callback, outHandle);
}

template <class FilterPred, class WriteArgsFn>
static bool DispatchEventChannel(const std::shared_ptr<ScriptEventServiceState> &state,
                                 ScriptEventChannelId channelId,
                                 const char *failurePrefix,
                                 FilterPred &&matches,
                                 WriteArgsFn &&writeArgs) {
    if (!state)
        return true;

    size_t limit = 0;
    ScriptMod *owner = nullptr;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->ContextView)
            return true;
        owner = state->Owner;
        if (owner && !owner->CanDispatchScriptServiceCallback())
            return true;
        ScriptEventChannelState &channel = ChannelAt(*state, channelId);
        if (channel.Nodes.empty())
            return true;
        ++channel.DispatchDepth;
        limit = channel.Nodes.size();
    }

    struct DepthGuard {
        std::shared_ptr<ScriptEventServiceState> State;
        ScriptEventChannelId ChannelId;
        ~DepthGuard() {
            std::vector<std::shared_ptr<ScriptEventListenerNode>> released;
            {
                std::lock_guard<std::mutex> guard(State->Mutex);
                ScriptEventChannelState &channel = ChannelAt(*State, ChannelId);
                if (channel.DispatchDepth > 0)
                    --channel.DispatchDepth;
                released = CompactChannelLocked(channel);
            }
            released.clear();
        }
    } depthGuard{state, channelId};

    bool overallOk = true;
    for (size_t i = 0; i < limit; ++i) {
        std::shared_ptr<ScriptEventListenerNode> node;
        ScriptModContextView *contextView = nullptr;
        {
            std::lock_guard<std::mutex> guard(state->Mutex);
            if (!state->Active)
                break;
            owner = state->Owner;
            contextView = state->ContextView;
            if (owner && !owner->CanDispatchScriptServiceCallback())
                break;
            ScriptEventChannelState &channel = ChannelAt(*state, channelId);
            if (i >= channel.Nodes.size())
                break;
            node = channel.Nodes[i];
            if (!node || node->Canceled || !matches(*node))
                continue;
            ++node->InFlight;
        }

        struct NodeInFlightGuard {
            std::shared_ptr<ScriptEventServiceState> State;
            std::shared_ptr<ScriptEventListenerNode> Node;
            ~NodeInFlightGuard() {
                if (Node) {
                    std::lock_guard<std::mutex> guard(State->Mutex);
                    if (Node->InFlight > 0)
                        --Node->InFlight;
                }
            }
        } inFlightGuard{state, node};

#ifdef BML_TEST
        if (node->TestCallback) {
            node->TestCallback();
            continue;
        }
#endif
        if (!node->Callback || !contextView)
            continue;

        struct ArgsPayload {
            ScriptModContextView *ContextView;
            const ScriptEventListenerNode *Node;
            const std::decay_t<WriteArgsFn> *Writer;
        } payload{contextView, node.get(), &writeArgs};

        ScriptFunctionCall call;
        call.Function = node->Callback;
        call.Object = nullptr;
        call.Owner = owner;
        call.Phase = ScriptDiagnosticPhase::Callback;
        call.FailurePrefix = failurePrefix;
        call.InvalidStateMessage = "Event listener has invalid runtime state.";
        call.ContextFailureMessage = "Unable to create AngelScript context for event listener.";
        call.SuspendedMessage = "script event listener suspended";
        call.WriteArgs = [](asIScriptContext *ctx, void *userdata) -> int {
            auto *p = static_cast<ArgsPayload *>(userdata);
            return (*p->Writer)(ctx, p->ContextView, *p->Node);
        };
        call.UserData = &payload;

        ScriptDiagnostic diagnostic;
        if (!ExecuteScriptFunction(call, diagnostic)) {
            overallOk = false;
            RecordEventDiagnostic(state, diagnostic, true);
            break;
        }
    }

    return overallOk;
}

bool ScriptEventService::DispatchGameEvent(ScriptGameEvent event) {
    return DispatchEventChannel(
        m_State, ScriptEventChannelId::GameEvent, GetScriptGameEventName(event),
        [event](const ScriptEventListenerNode &node) {
            return node.Wildcard || node.FilterValue == static_cast<int>(event);
        },
        [event](asIScriptContext *ctx, ScriptModContextView *contextView,
                const ScriptEventListenerNode &node) -> int {
            int code = ctx->SetArgObject(0, contextView);
            if (code >= 0 && node.Wildcard)
                code = ctx->SetArgDWord(1, static_cast<asDWORD>(event));
            return code;
        });
}

template <class EventView>
static bool DispatchPayloadChannel(const std::shared_ptr<ScriptEventServiceState> &state,
                                   ScriptEventChannelId channelId,
                                   const char *failurePrefix,
                                   const EventView &event) {
    return DispatchEventChannel(
        state, channelId, failurePrefix, [](const ScriptEventListenerNode &) { return true; },
        [&event](asIScriptContext *ctx, ScriptModContextView *contextView,
                 const ScriptEventListenerNode &) -> int {
            int code = ctx->SetArgObject(0, contextView);
            if (code >= 0)
                code = ctx->SetArgObject(1, const_cast<EventView *>(&event));
            return code;
        });
}

bool ScriptEventService::DispatchCheatChanged(const ScriptCheatEventView &event) {
    return DispatchPayloadChannel(m_State, ScriptEventChannelId::CheatChanged,
                                  "OnCheatChanged listener failed", event);
}

bool ScriptEventService::DispatchLoadObject(const ScriptLoadObjectEventView &event) {
    return DispatchPayloadChannel(m_State, ScriptEventChannelId::LoadObject,
                                  "OnLoadObject listener failed", event);
}

bool ScriptEventService::DispatchLoadScript(const ScriptLoadScriptEventView &event) {
    return DispatchPayloadChannel(m_State, ScriptEventChannelId::LoadScript,
                                  "OnLoadScript listener failed", event);
}

bool ScriptEventService::DispatchCommand(const ScriptCommandEventView &event) {
    const ScriptCommandEventPhase phase = event.GetPhase();
    return DispatchEventChannel(
        m_State, ScriptEventChannelId::Command,
        phase == ScriptCommandEventPre ? "OnPreCommand listener failed"
                                       : "OnPostCommand listener failed",
        [phase](const ScriptEventListenerNode &node) {
            if (node.CommandFilter == ScriptCommandPhaseFilter::Pre)
                return phase == ScriptCommandEventPre;
            if (node.CommandFilter == ScriptCommandPhaseFilter::Post)
                return phase == ScriptCommandEventPost;
            return true;
        },
        [&event](asIScriptContext *ctx, ScriptModContextView *contextView,
                 const ScriptEventListenerNode &) -> int {
            int code = ctx->SetArgObject(0, contextView);
            if (code >= 0)
                code = ctx->SetArgObject(1, const_cast<ScriptCommandEventView *>(&event));
            return code;
        });
}

bool ScriptEventService::DispatchConfigChanged(const ScriptConfigEventView &event) {
    return DispatchPayloadChannel(m_State, ScriptEventChannelId::ConfigChanged,
                                  "OnConfigChanged listener failed", event);
}

bool ScriptEventService::DispatchPhysicalize(const ScriptPhysicalizeEventView &event) {
    return DispatchPayloadChannel(m_State, ScriptEventChannelId::Physicalize,
                                  "OnPhysicalize listener failed", event);
}

bool ScriptEventService::DispatchUnphysicalize(const ScriptObjectEventView &event) {
    return DispatchPayloadChannel(m_State, ScriptEventChannelId::Unphysicalize,
                                  "OnUnphysicalize listener failed", event);
}

bool ScriptEventService::HasRegisteredDelegate(const asIScriptFunction *callback) const {
    if (!callback || !m_State)
        return false;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    for (const auto &channel : m_State->Channels) {
        for (const auto &node : channel.Nodes) {
            if (!node || node->Canceled || !node->Callback)
                continue;
            if (node->Callback == callback ||
                (node->Callback->GetFuncType() == asFUNC_DELEGATE &&
                 node->Callback->GetDelegateFunction() == callback)) {
                return true;
            }
        }
    }
    return false;
}

size_t ScriptEventService::GetListenerCount() const {
    if (!m_State)
        return 0;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    size_t count = 0;
    for (const auto &channel : m_State->Channels) {
        for (const auto &node : channel.Nodes) {
            if (node && !node->Canceled)
                ++count;
        }
    }
    return count;
}

#ifdef BML_TEST
int ScriptEventService::AddTestGameEventListener(ScriptGameEvent event,
                                                 bool wildcard,
                                                 std::function<void()> callback,
                                                 ScriptEventHandle *&outHandle) {
    outHandle = nullptr;
    if (!m_State)
        return BML_ERROR_INVALID_HANDLE;
    if (!callback)
        return BML_ERROR_INVALID_PARAMETER;
    if (!wildcard && (event < 0 || event >= ScriptGameEventCount))
        return BML_ERROR_INVALID_PARAMETER;

    std::lock_guard<std::mutex> guard(m_State->Mutex);
    if (!m_State->Active)
        return BML_ERROR_INVALID_HANDLE;
    if (!m_State->Accepting)
        return BML_ERROR_FROZEN;

    auto node = std::make_shared<ScriptEventListenerNode>();
    node->Id = m_State->NextId++;
    if (m_State->NextId == 0)
        m_State->NextId = 1;
    node->Generation = m_State->NextGeneration++;
    if (m_State->NextGeneration == 0)
        m_State->NextGeneration = 1;
    node->FilterValue = wildcard ? -1 : static_cast<int>(event);
    node->Wildcard = wildcard;
    node->TestCallback = std::move(callback);
    auto authorScope =
        m_State->ContextView ? m_State->ContextView->RuntimeScope().lock() : nullptr;
    node->Ticket = std::make_shared<ScriptControlTicket>(authorScope);

    auto *handle = new (std::nothrow) ScriptEventHandle(
        m_State, ScriptEventChannelId::GameEvent, node->Id, node->Generation);
    if (!handle)
        return BML_ERROR_OUT_OF_MEMORY;
    handle->Ticket = node->Ticket;

    ChannelAt(*m_State, ScriptEventChannelId::GameEvent).Nodes.push_back(std::move(node));
    outHandle = handle;
    return BML_OK;
}
#endif

} // namespace BML
