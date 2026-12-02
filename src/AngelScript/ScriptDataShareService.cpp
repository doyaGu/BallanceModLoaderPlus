#include "ScriptStringInterop.h"

#include "ScriptDataShareService.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <new>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Api/ModApi.h"
#include "BML/Detail/Format.hpp"
#include "DataShare/DataShare.h"
#include "Loader/ModContext.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include "ScriptModContextView.h"
#include "ScriptModRuntime.h"

namespace BML {

struct ScriptDataShareRequestEntry {
    unsigned int Generation = 0;
    asIScriptFunction *Callback = nullptr;
    bool OwnsFunctionRef = false;
    std::string Key;
    std::string Scope;
    BML_DataShareRequest NativeRequest = BML_DATASHARE_INVALID_REQUEST;
    bool CallbackSeen = false;
    bool CleanupSeen = false;
    bool Canceled = false;
    bool PendingCancel = false;
    int ActiveCalls = 0;
    int QueuedCalls = 0;
    std::shared_ptr<ScriptControlTicket> Ticket;
#ifdef BML_TEST
    std::function<void(const ScriptDataShareEventView &)> TestCallback;
#endif
};

struct PendingDataShareCallback {
    int Id = 0;
    unsigned int Generation = 0;
    std::vector<uint8_t> Data;
};

struct DataShareCallbackInvocation {
    ScriptMod *Owner = nullptr;
    ScriptModContextView *ContextView = nullptr;
    asIScriptFunction *Callback = nullptr;
    std::string Key;
#ifdef BML_TEST
    std::function<void(const ScriptDataShareEventView &)> TestCallback;
#endif
};

class ScriptDataShareServiceState {
public:
    ~ScriptDataShareServiceState() {
        for (auto &[id, entry] : Requests) {
            (void)id;
            if (entry.Ticket)
                entry.Ticket->Terminal = true;
            if (entry.OwnsFunctionRef && entry.Callback) {
                entry.Callback->Release();
                entry.OwnsFunctionRef = false;
            }
            entry.Callback = nullptr;
        }
        for (asIScriptFunction *fn : DeferredFunctionReleases) {
            if (fn)
                fn->Release();
        }
        DeferredFunctionReleases.clear();
    }

    ModContext *Context = nullptr;
    ScriptMod *Owner = nullptr;
    ScriptModRuntime *Runtime = nullptr;
    ScriptModContextView *ContextView = nullptr;
    std::string OwnerId;
    bool Active = false;
    bool Accepting = false;
    int NextRequestId = 1;
    unsigned int NextGeneration = 1;
    mutable std::mutex Mutex;
    std::unordered_map<int, ScriptDataShareRequestEntry> Requests;
    std::deque<PendingDataShareCallback> PendingCallbacks;
    std::vector<asIScriptFunction *> DeferredFunctionReleases;
};

struct ScriptDataShareRequestCookie {
    std::weak_ptr<ScriptDataShareServiceState> State;
    int Id = 0;
    unsigned int Generation = 0;
};

static bool IsValidDataShareKey(const std::string &key) {
    return !key.empty() && key.size() <= 255 && BML::Detail::IsText(key);
}

static bool IsDataShareCallbackSignature(asIScriptFunction *callback) {
    const ScriptFunctionParam params[] = {
        {"BML::Context", asTM_INREF | asTM_CONST},
        {"BML::DataShareEvent", asTM_INREF | asTM_CONST},
    };
    return ScriptFunctionHasSignature(callback, asTYPEID_VOID, params, 2);
}

static void ReleaseScriptDataShareRequestEntry(ScriptDataShareRequestEntry &entry) {
    if (entry.Ticket)
        entry.Ticket->Terminal = true;
    if (entry.OwnsFunctionRef && entry.Callback) {
        entry.Callback->Release();
        entry.OwnsFunctionRef = false;
    }
    entry.Callback = nullptr;
}

static void DetachFunctionReleaseLocked(ScriptDataShareServiceState &state,
                                        ScriptDataShareRequestEntry &entry) {
    if (entry.Ticket)
        entry.Ticket->Terminal = true;
    if (entry.OwnsFunctionRef && entry.Callback) {
        state.DeferredFunctionReleases.push_back(entry.Callback);
        entry.OwnsFunctionRef = false;
    }
    entry.Callback = nullptr;
}

static void DrainDeferredFunctionReleases(const std::shared_ptr<ScriptDataShareServiceState> &state) {
    if (!state)
        return;
    std::vector<asIScriptFunction *> toRelease;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (state->DeferredFunctionReleases.empty())
            return;
        toRelease.swap(state->DeferredFunctionReleases);
    }
    for (asIScriptFunction *fn : toRelease) {
        if (fn)
            fn->Release();
    }
}

struct DataShareFunctionCallArgs {
    ScriptModContextView *ContextView = nullptr;
    ScriptDataShareEventView *Event = nullptr;
};

static int WriteDataShareFunctionArgs(asIScriptContext *context, void *userdata) {
    auto *args = static_cast<DataShareFunctionCallArgs *>(userdata);
    int code = context->SetArgObject(0, args ? args->ContextView : nullptr);
    if (code >= 0)
        code = context->SetArgObject(1, args ? args->Event : nullptr);
    return code;
}

static void RetireRequestEntryLocked(const std::shared_ptr<ScriptDataShareServiceState> &state, int id) {
    auto it = state->Requests.find(id);
    if (it == state->Requests.end())
        return;
    if (it->second.ActiveCalls > 0 || it->second.QueuedCalls > 0 || !it->second.CleanupSeen) {
        it->second.PendingCancel = true;
        return;
    }
    DetachFunctionReleaseLocked(*state, it->second);
    state->Requests.erase(it);
}

static void PurgeQueuedCallbacksForEntryLocked(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                               int id) {
    state->PendingCallbacks.erase(
        std::remove_if(state->PendingCallbacks.begin(),
                       state->PendingCallbacks.end(),
                       [id](const PendingDataShareCallback &pending) {
                           return pending.Id == id;
                       }),
        state->PendingCallbacks.end());
}

static void CancelDataShareRequest(const std::string &scope,
                                   const std::string &ownerId,
                                   BML_DataShareRequest request) noexcept {
    if (request == BML_DATASHARE_INVALID_REQUEST)
        return;

    BML_DataShare *share = BML_GetDataShare(scope.empty() ? nullptr : scope.c_str());
    if (!share)
        return;
    if (!ownerId.empty())
        (void)BML_DataShare_CancelRequestForOwner(share, ownerId.c_str(), request);
    else
        (void)BML_DataShare_CancelRequest(share, request);
    BML_DataShare_Release(share);
}

static bool ExecuteDataShareCallback(asIScriptFunction *callback,
                                     ScriptMod *owner,
                                     ScriptModContextView *contextView,
                                     ScriptDataShareEventView *event,
                                     ScriptDiagnostic &diagnostic) {
    if (!callback || !contextView || !event) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Callback,
                                          "DataShare request callback has invalid runtime state.");
        return false;
    }

    DataShareFunctionCallArgs args = {contextView, event};
    ScriptFunctionCall call;
    call.Function = callback;
    call.Owner = owner;
    call.Phase = ScriptDiagnosticPhase::Callback;
    call.FailurePrefix = "DataShare request callback failed";
    call.InvalidStateMessage = "DataShare request callback has invalid runtime state.";
    call.ContextFailureMessage = "Unable to create AngelScript context for DataShare request callback.";
    call.SuspendedMessage = "script DataShare request callback suspended";
    call.WriteArgs = WriteDataShareFunctionArgs;
    call.UserData = &args;
    return ExecuteScriptFunction(call, diagnostic);
}

static void QueueDataShareRequest(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                  int id,
                                  unsigned int generation,
                                  const void *data,
                                  size_t size) noexcept {
    if (!state)
        return;

    try {
        PendingDataShareCallback event;
        event.Id = id;
        event.Generation = generation;
        if (data && size > 0) {
            const auto *bytes = static_cast<const uint8_t *>(data);
            event.Data.assign(bytes, bytes + size);
        }

        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Requests.find(id);
        if (it == state->Requests.end() || it->second.Generation != generation)
            return;
        it->second.CallbackSeen = true;
        it->second.NativeRequest = BML_DATASHARE_INVALID_REQUEST;
        if (!state->Active || !state->Accepting || it->second.Canceled) {
            if (it->second.Ticket)
                it->second.Ticket->Terminal = true;
            return;
        }

        state->PendingCallbacks.push_back(std::move(event));
        ++it->second.QueuedCalls;
    } catch (...) {
        // DataShare invokes this through a C callback; exceptions must not escape.
    }
}

static void HandleDataShareCleanup(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                   int id,
                                   unsigned int generation) noexcept {
    if (!state)
        return;
    try {
        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Requests.find(id);
        if (it == state->Requests.end() || it->second.Generation != generation)
            return;
        it->second.CleanupSeen = true;
        it->second.NativeRequest = BML_DATASHARE_INVALID_REQUEST;
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0) {
            DetachFunctionReleaseLocked(*state, it->second);
            state->Requests.erase(it);
        } else {
            it->second.PendingCancel = true;
        }
    } catch (...) {
    }
}

static bool DequeueDataShareCallback(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                     PendingDataShareCallback &event) {
    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active || !state->Accepting || state->PendingCallbacks.empty())
        return false;
    event = std::move(state->PendingCallbacks.front());
    state->PendingCallbacks.pop_front();
    return true;
}

static void FinishQueuedDataShareCallback(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                          int id,
                                          unsigned int generation) {
    if (!state)
        return;
    std::lock_guard<std::mutex> guard(state->Mutex);
    auto it = state->Requests.find(id);
    if (it == state->Requests.end() || it->second.Generation != generation)
        return;
    if (it->second.ActiveCalls > 0)
        --it->second.ActiveCalls;
    if (it->second.Ticket)
        it->second.Ticket->Terminal = true;
    it->second.PendingCancel = true;
    if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.CleanupSeen)
        RetireRequestEntryLocked(state, id);
}

static bool PrepareQueuedDataShareCallback(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                           const PendingDataShareCallback &event,
                                           DataShareCallbackInvocation &invocation) {
    invocation = DataShareCallbackInvocation();
    if (!state)
        return false;

    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active || !state->Accepting)
        return false;
    auto it = state->Requests.find(event.Id);
    if (it == state->Requests.end() || it->second.Generation != event.Generation)
        return false;
    if (it->second.QueuedCalls > 0)
        --it->second.QueuedCalls;
    if (it->second.Canceled) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.CleanupSeen)
            RetireRequestEntryLocked(state, event.Id);
        return false;
    }

    invocation.Owner = state->Owner;
    if (invocation.Owner && !invocation.Owner->CanDispatchScriptServiceCallback()) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.CleanupSeen)
            RetireRequestEntryLocked(state, event.Id);
        return false;
    }

#ifdef BML_TEST
    const bool hasTestCallback = static_cast<bool>(it->second.TestCallback);
    if ((!state->ContextView || !it->second.Callback) && !hasTestCallback) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.CleanupSeen)
            RetireRequestEntryLocked(state, event.Id);
        return false;
    }
#else
    if (!state->ContextView || !it->second.Callback) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.CleanupSeen)
            RetireRequestEntryLocked(state, event.Id);
        return false;
    }
#endif

    ++it->second.ActiveCalls;
    invocation.ContextView = state->ContextView;
    invocation.Callback = it->second.Callback;
    invocation.Key = it->second.Key;
#ifdef BML_TEST
    invocation.TestCallback = it->second.TestCallback;
#endif
    return true;
}

static bool ProcessQueuedDataShareCallback(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                           const PendingDataShareCallback &pending) {
    DataShareCallbackInvocation invocation;
    if (!PrepareQueuedDataShareCallback(state, pending, invocation))
        return true;

    const void *payload = pending.Data.empty() ? nullptr : pending.Data.data();
    ScriptDataShareEventView event(&invocation.Key, payload, pending.Data.size());
    ScriptDiagnostic diagnostic;
    bool ok = true;
#ifdef BML_TEST
    if (!invocation.Callback) {
        invocation.TestCallback(event);
    } else
#endif
    {
        ok = ExecuteDataShareCallback(invocation.Callback,
                                      invocation.Owner,
                                      invocation.ContextView,
                                      &event,
                                      diagnostic);
    }
    FinishQueuedDataShareCallback(state, pending.Id, pending.Generation);
    if (!ok && invocation.Owner)
        invocation.Owner->ReportCallbackFailure(diagnostic);
    return ok;
}

static void BML_CDECL OnDataShareRequest(const char *, const void *data, size_t size, void *userdata) {
    auto *cookie = static_cast<ScriptDataShareRequestCookie *>(userdata);
    if (!cookie)
        return;
    QueueDataShareRequest(cookie->State.lock(), cookie->Id, cookie->Generation, data, size);
}

static void BML_CDECL CleanupDataShareRequest(const char *, void *userdata) {
    auto *cookie = static_cast<ScriptDataShareRequestCookie *>(userdata);
    if (!cookie)
        return;
    HandleDataShareCleanup(cookie->State.lock(), cookie->Id, cookie->Generation);
    delete cookie;
}

ScriptDataShareEventView::ScriptDataShareEventView(const std::string *key,
                                                   const void *data,
                                                   size_t size)
    : m_Key(key ? *key : std::string()) {
    if (data && size > 0) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        m_Data.assign(bytes, bytes + size);
    }
}

std::string ScriptDataShareEventView::GetKey() const {
    return m_Key;
}

int ScriptDataShareEventView::ReadString(std::string &out) const try {
    out.clear();
    if (m_Data.empty())
        return BML_OK;
    size_t len = m_Data.size();
    if (m_Data.back() == 0)
        --len;
    const std::string_view text(reinterpret_cast<const char *>(m_Data.data()), len);
    if (!BML::Detail::IsText(text))
        return BML_ERROR_TYPE_MISMATCH;
    out.assign(text);
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

int ScriptDataShareEventView::ReadBool(bool &out) const {
    if (m_Data.size() != 1u || m_Data[0] > 1u)
        return BML_ERROR_TYPE_MISMATCH;
    out = m_Data[0] != 0u;
    return BML_OK;
}

template <typename T>
static int ReadScalarValue(const std::vector<uint8_t> &data, T &out) {
    if (data.size() != sizeof(T))
        return BML_ERROR_TYPE_MISMATCH;
    std::memcpy(&out, data.data(), sizeof(T));
    return BML_OK;
}

int ScriptDataShareEventView::ReadInt(int32_t &out) const {
    return ReadScalarValue(m_Data, out);
}

int ScriptDataShareEventView::ReadInt64(int64_t &out) const {
    return ReadScalarValue(m_Data, out);
}

int ScriptDataShareEventView::ReadUInt(uint32_t &out) const {
    return ReadScalarValue(m_Data, out);
}

int ScriptDataShareEventView::ReadUInt64(uint64_t &out) const {
    return ReadScalarValue(m_Data, out);
}

int ScriptDataShareEventView::ReadFloat(float &out) const {
    return ReadScalarValue(m_Data, out);
}

int ScriptDataShareEventView::ReadDouble(double &out) const {
    return ReadScalarValue(m_Data, out);
}

ScriptDataShareHandle::ScriptDataShareHandle(std::weak_ptr<ScriptDataShareServiceState> state,
                                             int id,
                                             unsigned int generation)
    : m_State(std::move(state)), m_Id(id), m_Generation(generation) {}

void ScriptDataShareHandle::AddRef() {
    ++m_RefCount;
}

void ScriptDataShareHandle::Release() {
    if (--m_RefCount <= 0)
        delete this;
}

bool ScriptDataShareHandle::IsValid() const {
    if (Ticket) {
        if (Ticket->Terminal)
            return false;
        ScriptRuntimeAccess access(*Ticket);
        if (access.Code() != BML_OK)
            return false;
    }
    std::shared_ptr<ScriptDataShareServiceState> state = m_State.lock();
    if (!state)
        return false;
    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active || !state->Accepting)
        return false;
    auto it = state->Requests.find(m_Id);
    return it != state->Requests.end() &&
           it->second.Generation == m_Generation &&
           !it->second.Canceled &&
           it->second.ActiveCalls == 0 &&
           !(it->second.CallbackSeen && it->second.QueuedCalls == 0) &&
           !(it->second.CleanupSeen && it->second.QueuedCalls == 0 && it->second.ActiveCalls == 0);
}

std::string ScriptDataShareHandle::GetKey() const {
    std::shared_ptr<ScriptDataShareServiceState> state = m_State.lock();
    if (!state)
        return {};
    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active)
        return {};
    auto it = state->Requests.find(m_Id);
    return it != state->Requests.end() && it->second.Generation == m_Generation && !it->second.Canceled
               ? it->second.Key
               : std::string();
}

int ScriptDataShareHandle::Cancel() {
    if (Ticket) {
        ScriptRuntimeAccess access(*Ticket, true);
        if (access.Code() != BML_OK)
            return access.Code();
        if (Ticket->Terminal)
            return BML_ERROR_INVALID_HANDLE;
    }
    std::shared_ptr<ScriptDataShareServiceState> state = m_State.lock();
    if (!state)
        return BML_ERROR_INVALID_HANDLE;
    std::string scope;
    std::string ownerId;
    BML_DataShareRequest nativeRequest = BML_DATASHARE_INVALID_REQUEST;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active)
            return BML_ERROR_INVALID_HANDLE;
        auto it = state->Requests.find(m_Id);
        if (it == state->Requests.end() ||
            it->second.Generation != m_Generation ||
            it->second.Canceled ||
            it->second.ActiveCalls > 0) {
            return BML_ERROR_INVALID_HANDLE;
        }
        scope = it->second.Scope;
        ownerId = state->OwnerId;
        nativeRequest = it->second.NativeRequest;
        it->second.NativeRequest = BML_DATASHARE_INVALID_REQUEST;
        it->second.Canceled = true;
        if (it->second.Ticket)
            it->second.Ticket->Terminal = true;
        PurgeQueuedCallbacksForEntryLocked(state, m_Id);
        it->second.QueuedCalls = 0;
        RetireRequestEntryLocked(state, m_Id);
    }
    CancelDataShareRequest(scope, ownerId, nativeRequest);
    DrainDeferredFunctionReleases(state);
    return BML_OK;
}

ScriptDataShareService::ScriptDataShareService()
    : m_State(std::make_shared<ScriptDataShareServiceState>()) {}

ScriptDataShareService::~ScriptDataShareService() {
    try {
        Release(nullptr);
    } catch (...) {
    }
}

bool ScriptDataShareService::Bind(ModContext *context,
                                  ScriptMod *owner,
                                  ScriptModRuntime *runtime,
                                  ScriptModContextView *contextView) {
    Release(nullptr);
    try {
        m_State = std::make_shared<ScriptDataShareServiceState>();
    } catch (const std::bad_alloc &) {
        return false;
    }
    try {
        const char *ownerId = owner ? owner->GetID() : nullptr;
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        m_State->Context = context;
        m_State->Owner = owner;
        m_State->Runtime = runtime;
        m_State->ContextView = contextView;
        m_State->OwnerId = ownerId ? ownerId : "";
        m_State->Active = true;
        m_State->Accepting = true;
        return true;
    } catch (...) {
        return false;
    }
}

void ScriptDataShareService::Freeze() {
    std::shared_ptr<ScriptDataShareServiceState> state = m_State;
    if (!state)
        return;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Accepting = false;
        state->PendingCallbacks.clear();
        for (auto it = state->Requests.begin(); it != state->Requests.end();) {
            it->second.QueuedCalls = 0;
            it->second.Canceled = true;
            it->second.PendingCancel = true;
            if (it->second.Ticket)
                it->second.Ticket->Terminal = true;
            if (it->second.ActiveCalls == 0 && it->second.CleanupSeen) {
                DetachFunctionReleaseLocked(*state, it->second);
                it = state->Requests.erase(it);
            } else {
                ++it;
            }
        }
    }
    DrainDeferredFunctionReleases(state);
}

static int FinalizeDataShareSubmit(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                   int requestId,
                                   unsigned int generation,
                                   BML_DataShareRequest nativeRequest,
                                   const std::string &scope,
                                   const std::string &ownerId,
                                   ScriptDataShareRequestCookie *cookie,
                                   ScriptDataShareOutcome &outOutcome) {
    bool deleteCookie = false;
    bool cancelNative = false;
    int resultCode = BML_OK;
    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::Queued;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Requests.find(requestId);
        if (nativeRequest == BML_DATASHARE_INVALID_REQUEST) {
            if (it == state->Requests.end() || it->second.Generation != generation) {
                resultCode = BML_ERROR_FAIL;
            } else if (!it->second.CallbackSeen && !it->second.CleanupSeen) {
                deleteCookie = true;
                DetachFunctionReleaseLocked(*state, it->second);
                state->Requests.erase(it);
                resultCode = BML_ERROR_FAIL;
            } else if (it->second.CallbackSeen) {
                outcome = ScriptDataShareOutcome::AlreadyCompleted;
                resultCode = BML_OK;
            } else {
                DetachFunctionReleaseLocked(*state, it->second);
                state->Requests.erase(it);
                resultCode = BML_ERROR_FAIL;
            }
        } else {
            if (it == state->Requests.end() || it->second.Generation != generation ||
                it->second.Canceled || !state->Active || !state->Accepting) {
                cancelNative = true;
                if (it != state->Requests.end() && it->second.Generation == generation &&
                    it->second.CallbackSeen) {
                    outcome = ScriptDataShareOutcome::AlreadyCompleted;
                }
                resultCode = BML_ERROR_CANCELLED;
            } else if (!it->second.CallbackSeen && !it->second.CleanupSeen) {
                it->second.NativeRequest = nativeRequest;
                outcome = ScriptDataShareOutcome::Queued;
                resultCode = BML_OK;
            } else if (it->second.CallbackSeen) {
                outcome = ScriptDataShareOutcome::AlreadyCompleted;
                resultCode = BML_OK;
            } else {
                resultCode = BML_ERROR_FAIL;
            }
        }
    }
    if (deleteCookie)
        delete cookie;
    if (cancelNative)
        CancelDataShareRequest(scope, ownerId, nativeRequest);
    DrainDeferredFunctionReleases(state);
    if (resultCode == BML_OK)
        outOutcome = outcome;
    return resultCode;
}

int ScriptDataShareService::RequestOnce(const std::string &scope,
                                        const std::string &key,
                                        asIScriptFunction *callback,
                                        ScriptDataShareHandle *&outHandle,
                                        ScriptDataShareOutcome *outOutcome) {
    outHandle = nullptr;
    if (outOutcome)
        *outOutcome = ScriptDataShareOutcome::AlreadyCompleted;
    std::shared_ptr<ScriptDataShareServiceState> state = m_State;
    if (!state)
        return BML_ERROR_INVALID_HANDLE;

    ScriptMod *owner = nullptr;
    ModContext *context = nullptr;
    std::string ownerId;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Context || !state->Owner)
            return BML_ERROR_INVALID_HANDLE;
        if (!state->Accepting)
            return BML_ERROR_FROZEN;
        owner = state->Owner;
        context = state->Context;
        ownerId = state->OwnerId;
    }
    if (!context || !owner)
        return BML_ERROR_INVALID_HANDLE;
    if (!Api::AcceptsModWork(*context, owner->Registration()))
        return BML_ERROR_FROZEN;
    if (!BML::Detail::IsText(scope) || !IsValidDataShareKey(key) ||
        !callback || !IsDataShareCallbackSignature(callback)) {
        return BML_ERROR_INVALID_PARAMETER;
    }

    BML_DataShare *share = BML_GetDataShare(scope.empty() ? nullptr : scope.c_str());
    if (!share)
        return BML_ERROR_UNAVAILABLE;

    ScriptDataShareRequestEntry entry;
    entry.Key = key;
    entry.Scope = scope;
    callback->AddRef();
    entry.Callback = callback;
    entry.OwnsFunctionRef = true;
    auto authorScope = state->ContextView ? state->ContextView->RuntimeScope().lock() : nullptr;
    auto ticket = std::make_shared<ScriptControlTicket>(authorScope);
    entry.Ticket = ticket;

    int requestId = 0;
    unsigned int generation = 0;
    int preSubmitError = BML_OK;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Accepting) {
            const bool active = state->Active;
            DetachFunctionReleaseLocked(*state, entry);
            preSubmitError = active ? BML_ERROR_FROZEN : BML_ERROR_INVALID_HANDLE;
        } else {
            requestId = state->NextRequestId++;
            entry.Generation = state->NextGeneration++;
            generation = entry.Generation;
            state->Requests.emplace(requestId, std::move(entry));
        }
    }
    if (preSubmitError != BML_OK) {
        BML_DataShare_Release(share);
        DrainDeferredFunctionReleases(state);
        return preSubmitError;
    }

    auto *cookie = new (std::nothrow) ScriptDataShareRequestCookie;
    if (!cookie) {
        {
            std::lock_guard<std::mutex> guard(state->Mutex);
            auto it = state->Requests.find(requestId);
            if (it != state->Requests.end() && it->second.Generation == generation) {
                DetachFunctionReleaseLocked(*state, it->second);
                state->Requests.erase(it);
            }
        }
        BML_DataShare_Release(share);
        DrainDeferredFunctionReleases(state);
        return BML_ERROR_OUT_OF_MEMORY;
    }
    cookie->State = state;
    cookie->Id = requestId;
    cookie->Generation = generation;

    ScriptDataShareHandle *handle =
        new (std::nothrow) ScriptDataShareHandle(state, requestId, generation);
    if (!handle) {
        delete cookie;
        {
            std::lock_guard<std::mutex> guard(state->Mutex);
            auto it = state->Requests.find(requestId);
            if (it != state->Requests.end() && it->second.Generation == generation) {
                DetachFunctionReleaseLocked(*state, it->second);
                state->Requests.erase(it);
            }
        }
        BML_DataShare_Release(share);
        DrainDeferredFunctionReleases(state);
        return BML_ERROR_OUT_OF_MEMORY;
    }
    handle->Ticket = std::move(ticket);

    const BML_DataShareRequest nativeRequest = BML_DataShare_RequestForOwner(
        share, ownerId.c_str(), key.c_str(), OnDataShareRequest, cookie, CleanupDataShareRequest);
    BML_DataShare_Release(share);

    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::Queued;
    const int resultCode = FinalizeDataShareSubmit(
        state, requestId, generation, nativeRequest, scope, ownerId, cookie, outcome);
    if (resultCode != BML_OK) {
        handle->Release();
        return resultCode;
    }

    if (outOutcome)
        *outOutcome = outcome;
    outHandle = handle;
    return BML_OK;
}

void ScriptDataShareService::ProcessQueuedCallbacks() {
    if (!m_State)
        return;

    std::shared_ptr<ScriptDataShareServiceState> state = m_State;
    DrainDeferredFunctionReleases(state);
    PendingDataShareCallback pending;
    while (DequeueDataShareCallback(state, pending)) {
        ProcessQueuedDataShareCallback(state, pending);
        pending = PendingDataShareCallback();
    }
    DrainDeferredFunctionReleases(state);
}

void ScriptDataShareService::Release(ScriptDiagnostic *) {
    std::shared_ptr<ScriptDataShareServiceState> releasedState = m_State;
    if (!releasedState)
        return;

    for (;;) {
        std::string scope;
        std::string ownerId;
        BML_DataShareRequest nativeRequest = BML_DATASHARE_INVALID_REQUEST;
        {
            std::lock_guard<std::mutex> guard(releasedState->Mutex);
            const auto pending = std::find_if(
                releasedState->Requests.begin(), releasedState->Requests.end(),
                [](const auto &entry) {
                    return entry.second.NativeRequest != BML_DATASHARE_INVALID_REQUEST;
                });
            if (pending == releasedState->Requests.end())
                break;
            scope = pending->second.Scope;
            ownerId = releasedState->OwnerId;
            nativeRequest = pending->second.NativeRequest;
            pending->second.NativeRequest = BML_DATASHARE_INVALID_REQUEST;
            pending->second.Canceled = true;
            if (pending->second.Ticket)
                pending->second.Ticket->Terminal = true;
        }
        CancelDataShareRequest(scope, ownerId, nativeRequest);
    }

    std::unordered_map<int, ScriptDataShareRequestEntry> retiredRequests;
    {
        std::lock_guard<std::mutex> guard(releasedState->Mutex);
        releasedState->Active = false;
        releasedState->Accepting = false;
        releasedState->PendingCallbacks.clear();
        retiredRequests.swap(releasedState->Requests);
    }
    for (auto &entry : retiredRequests)
        ReleaseScriptDataShareRequestEntry(entry.second);
    DrainDeferredFunctionReleases(releasedState);
    m_State.reset();
}

size_t ScriptDataShareService::GetActiveCount() const {
    if (!m_State)
        return 0;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    if (!m_State->Active)
        return 0;
    size_t count = 0;
    for (const auto &request : m_State->Requests) {
        if (!request.second.Canceled &&
            !(request.second.CleanupSeen && request.second.QueuedCalls == 0 &&
              request.second.ActiveCalls == 0)) {
            ++count;
        }
    }
    return count;
}

size_t ScriptDataShareService::GetQueuedCallbackCount() const {
    if (!m_State)
        return 0;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    if (!m_State->Active)
        return 0;

    size_t queuedCalls = 0;
    for (const auto &request : m_State->Requests) {
        if (request.second.QueuedCalls > 0)
            queuedCalls += static_cast<size_t>(request.second.QueuedCalls);
    }
    return std::max(m_State->PendingCallbacks.size(), queuedCalls);
}

#ifdef BML_TEST
ScriptDataShareHandle *ScriptDataShareService::AddTestRequestForRelease(
    const std::string &key,
    std::function<void(const ScriptDataShareEventView &)> callback,
    const std::string &scope,
    ScriptDataShareOutcome *outOutcome,
    int *outCode,
    const char *ownerOverride) {
    if (outOutcome)
        *outOutcome = ScriptDataShareOutcome::AlreadyCompleted;
    if (outCode)
        *outCode = BML_ERROR_INVALID_PARAMETER;
    if (!m_State || key.empty())
        return nullptr;
    std::shared_ptr<ScriptDataShareServiceState> state = m_State;

    BML_DataShare *share = BML_GetDataShare(scope.empty() ? nullptr : scope.c_str());
    if (!share) {
        if (outCode)
            *outCode = BML_ERROR_UNAVAILABLE;
        return nullptr;
    }

    ScriptDataShareRequestEntry entry;
    entry.Key = key;
    entry.Scope = scope;
    entry.TestCallback = callback ? std::move(callback)
                                  : std::function<void(const ScriptDataShareEventView &)>{[](const ScriptDataShareEventView &) {}};

    int requestId = 0;
    unsigned int generation = 0;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Active = true;
        state->Accepting = true;
        if (ownerOverride)
            state->OwnerId = ownerOverride;
        requestId = state->NextRequestId++;
        entry.Generation = state->NextGeneration++;
        generation = entry.Generation;
        state->Requests.emplace(requestId, std::move(entry));
    }

    auto *cookie = new (std::nothrow) ScriptDataShareRequestCookie;
    if (!cookie) {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Requests.erase(requestId);
        BML_DataShare_Release(share);
        if (outCode)
            *outCode = BML_ERROR_OUT_OF_MEMORY;
        return nullptr;
    }
    cookie->State = state;
    cookie->Id = requestId;
    cookie->Generation = generation;

    auto *handle = new (std::nothrow) ScriptDataShareHandle(state, requestId, generation);
    if (!handle) {
        delete cookie;
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Requests.erase(requestId);
        BML_DataShare_Release(share);
        if (outCode)
            *outCode = BML_ERROR_OUT_OF_MEMORY;
        return nullptr;
    }

    const BML_DataShareRequest nativeRequest =
        (ownerOverride && ownerOverride[0] != '\0')
            ? BML_DataShare_RequestForOwner(share, ownerOverride, key.c_str(),
                                            OnDataShareRequest, cookie, CleanupDataShareRequest)
            : BML_DataShare_Request(share, key.c_str(), OnDataShareRequest, cookie,
                                    CleanupDataShareRequest);
    BML_DataShare_Release(share);

    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::Queued;
    const int code = FinalizeDataShareSubmit(
        state, requestId, generation, nativeRequest, scope,
        ownerOverride ? ownerOverride : "", cookie, outcome);
    if (outCode)
        *outCode = code;
    if (code != BML_OK) {
        handle->Release();
        return nullptr;
    }
    if (outOutcome)
        *outOutcome = outcome;
    return handle;
}
#endif

} // namespace BML
