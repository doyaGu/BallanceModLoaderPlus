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

struct ScriptDataShareWatchEntry {
    unsigned int Generation = 0;
    asIScriptFunction *Callback = nullptr;
    bool OwnsFunctionRef = false;
    std::string Key;
    std::string Scope;
    uint32_t Mode = BML_DATASHARE_WATCH_ONCE;
    BML_DataShareWatch NativeWatch = BML_DATASHARE_INVALID_WATCH;
    bool CallbackSeen = false;
    bool ReleaseSeen = false;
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
    uint64_t Version = 0;
    ScriptDataShareEventKind Kind = ScriptDataShareEventKind::Set;
    uint32_t Flags = BML_DATASHARE_EVENT_NONE;
    std::vector<uint8_t> Data;
};

struct DataShareCallbackInvocation {
    ScriptMod *Owner = nullptr;
    ScriptModContextView *ContextView = nullptr;
    asIScriptFunction *Callback = nullptr;
    std::string Key;
    uint32_t Mode = BML_DATASHARE_WATCH_ONCE;
#ifdef BML_TEST
    std::function<void(const ScriptDataShareEventView &)> TestCallback;
#endif
};

class ScriptDataShareServiceState {
public:
    ~ScriptDataShareServiceState() {
        for (auto &[id, entry] : Watches) {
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
    BML_ModContextHandle OwnerContextHandle = 0;
    bool Active = false;
    bool Accepting = false;
    int NextWatchId = 1;
    unsigned int NextGeneration = 1;
    mutable std::mutex Mutex;
    std::unordered_map<int, ScriptDataShareWatchEntry> Watches;
    std::deque<PendingDataShareCallback> PendingCallbacks;
    std::vector<asIScriptFunction *> DeferredFunctionReleases;
};

struct ScriptDataShareWatchCookie {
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

static void ReleaseScriptDataShareWatchEntry(ScriptDataShareWatchEntry &entry) {
    if (entry.Ticket)
        entry.Ticket->Terminal = true;
    if (entry.OwnsFunctionRef && entry.Callback) {
        entry.Callback->Release();
        entry.OwnsFunctionRef = false;
    }
    entry.Callback = nullptr;
}

static void DetachFunctionReleaseLocked(ScriptDataShareServiceState &state,
                                        ScriptDataShareWatchEntry &entry) {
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

static void RetireWatchEntryLocked(const std::shared_ptr<ScriptDataShareServiceState> &state, int id) {
    auto it = state->Watches.find(id);
    if (it == state->Watches.end())
        return;
    if (it->second.ActiveCalls > 0 || it->second.QueuedCalls > 0 || !it->second.ReleaseSeen) {
        it->second.PendingCancel = true;
        return;
    }
    DetachFunctionReleaseLocked(*state, it->second);
    state->Watches.erase(it);
}

static void PurgeQueuedCallbacksForEntryLocked(
    const std::shared_ptr<ScriptDataShareServiceState> &state, int id) {
    state->PendingCallbacks.erase(
        std::remove_if(state->PendingCallbacks.begin(),
                       state->PendingCallbacks.end(),
                       [id](const PendingDataShareCallback &pending) {
                           return pending.Id == id;
                       }),
        state->PendingCallbacks.end());
}

static int CancelNativeDataShareWatch(const std::string &scope,
                                      BML_ModContextHandle ownerHandle,
                                      BML_DataShareWatch nativeWatch) noexcept {
    if (nativeWatch == BML_DATASHARE_INVALID_WATCH)
        return BML_OK;
    if (ownerHandle == 0)
        return BML_ERROR_INVALID_HANDLE;

    BML_DataShare *share = BML_GetDataShare(scope.empty() ? nullptr : scope.c_str());
    if (!share)
        return BML_ERROR_UNAVAILABLE;
    const int status = BML_DataShare_CancelWatch(share, ownerHandle, nativeWatch);
    BML_DataShare_Release(share);
    return status;
}

static bool ExecuteDataShareCallback(asIScriptFunction *callback,
                                     ScriptMod *owner,
                                     ScriptModContextView *contextView,
                                     ScriptDataShareEventView *event,
                                     ScriptDiagnostic &diagnostic) {
    if (!callback || !contextView || !event) {
        diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Callback,
                                          "DataShare callback has invalid runtime state.");
        return false;
    }

    DataShareFunctionCallArgs args = {contextView, event};
    ScriptFunctionCall call;
    call.Function = callback;
    call.Owner = owner;
    call.Phase = ScriptDiagnosticPhase::Callback;
    call.FailurePrefix = "DataShare callback failed";
    call.InvalidStateMessage = "DataShare callback has invalid runtime state.";
    call.ContextFailureMessage = "Unable to create AngelScript context for DataShare callback.";
    call.SuspendedMessage = "script DataShare callback suspended";
    call.WriteArgs = WriteDataShareFunctionArgs;
    call.UserData = &args;
    return ExecuteScriptFunction(call, diagnostic);
}

static void QueueDataShareEvent(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                int id,
                                unsigned int generation,
                                const BML_DataShareEvent *rawEvent) noexcept {
    if (!state || !rawEvent)
        return;

    try {
        PendingDataShareCallback pending;
        pending.Id = id;
        pending.Generation = generation;
        pending.Version = rawEvent->Version;
        pending.Kind = rawEvent->Kind == BML_DATASHARE_EVENT_REMOVE
                           ? ScriptDataShareEventKind::Remove
                           : ScriptDataShareEventKind::Set;
        pending.Flags = rawEvent->Flags;
        if (pending.Kind == ScriptDataShareEventKind::Set &&
            rawEvent->Data && rawEvent->DataSize > 0) {
            const auto *bytes = static_cast<const uint8_t *>(rawEvent->Data);
            pending.Data.assign(bytes, bytes + rawEvent->DataSize);
        }

        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Watches.find(id);
        if (it == state->Watches.end() || it->second.Generation != generation)
            return;
        it->second.CallbackSeen = true;
        if (it->second.Mode == BML_DATASHARE_WATCH_ONCE ||
            (rawEvent->Flags & BML_DATASHARE_EVENT_FINAL) != 0) {
            it->second.NativeWatch = BML_DATASHARE_INVALID_WATCH;
        }
        if (!state->Active || !state->Accepting || it->second.Canceled) {
            if (it->second.Ticket)
                it->second.Ticket->Terminal = true;
            return;
        }

        if (it->second.Mode == BML_DATASHARE_WATCH_CONTINUOUS) {
            for (auto &existing : state->PendingCallbacks) {
                if (existing.Id == id && existing.Generation == generation) {
                    existing.Version = pending.Version;
                    existing.Kind = pending.Kind;
                    existing.Flags = pending.Flags & BML_DATASHARE_EVENT_FINAL;
                    existing.Data = std::move(pending.Data);
                    return;
                }
            }
        }

        state->PendingCallbacks.push_back(std::move(pending));
        ++it->second.QueuedCalls;
    } catch (...) {
    }
}

static void HandleDataShareRelease(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                   int id,
                                   unsigned int generation) noexcept {
    if (!state)
        return;
    try {
        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Watches.find(id);
        if (it == state->Watches.end() || it->second.Generation != generation)
            return;
        it->second.ReleaseSeen = true;
        it->second.NativeWatch = BML_DATASHARE_INVALID_WATCH;
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0) {
            DetachFunctionReleaseLocked(*state, it->second);
            state->Watches.erase(it);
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
                                          unsigned int generation,
                                          uint32_t eventFlags) {
    if (!state)
        return;
    std::lock_guard<std::mutex> guard(state->Mutex);
    auto it = state->Watches.find(id);
    if (it == state->Watches.end() || it->second.Generation != generation)
        return;
    if (it->second.ActiveCalls > 0)
        --it->second.ActiveCalls;

    const bool isFinal = it->second.Mode == BML_DATASHARE_WATCH_ONCE ||
                         (eventFlags & BML_DATASHARE_EVENT_FINAL) != 0 ||
                         it->second.Canceled || it->second.PendingCancel;
    if (isFinal) {
        if (it->second.Ticket)
            it->second.Ticket->Terminal = true;
        it->second.PendingCancel = true;
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.ReleaseSeen)
            RetireWatchEntryLocked(state, id);
    }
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
    auto it = state->Watches.find(event.Id);
    if (it == state->Watches.end() || it->second.Generation != event.Generation)
        return false;
    if (it->second.QueuedCalls > 0)
        --it->second.QueuedCalls;
    if (it->second.Canceled) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.ReleaseSeen)
            RetireWatchEntryLocked(state, event.Id);
        return false;
    }

    invocation.Owner = state->Owner;
    if (invocation.Owner && !invocation.Owner->CanDispatchScriptServiceCallback()) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.ReleaseSeen)
            RetireWatchEntryLocked(state, event.Id);
        return false;
    }

#ifdef BML_TEST
    const bool hasTestCallback = static_cast<bool>(it->second.TestCallback);
    if ((!state->ContextView || !it->second.Callback) && !hasTestCallback) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.ReleaseSeen)
            RetireWatchEntryLocked(state, event.Id);
        return false;
    }
#else
    if (!state->ContextView || !it->second.Callback) {
        if (it->second.ActiveCalls == 0 && it->second.QueuedCalls == 0 && it->second.ReleaseSeen)
            RetireWatchEntryLocked(state, event.Id);
        return false;
    }
#endif

    ++it->second.ActiveCalls;
    invocation.ContextView = state->ContextView;
    invocation.Callback = it->second.Callback;
    invocation.Key = it->second.Key;
    invocation.Mode = it->second.Mode;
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
    ScriptDataShareEventView event(&invocation.Key, payload, pending.Data.size(),
                                   pending.Version, pending.Kind, pending.Flags);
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
    FinishQueuedDataShareCallback(state, pending.Id, pending.Generation, pending.Flags);
    if (!ok && invocation.Owner)
        invocation.Owner->ReportCallbackFailure(diagnostic);
    return ok;
}

static void BML_CDECL OnDataShareWatchEvent(const BML_DataShareEvent *event, void *userdata) {
    auto *cookie = static_cast<ScriptDataShareWatchCookie *>(userdata);
    if (!cookie)
        return;
    QueueDataShareEvent(cookie->State.lock(), cookie->Id, cookie->Generation, event);
}

static void BML_CDECL ReleaseDataShareWatchCookie(void *userdata) {
    auto *cookie = static_cast<ScriptDataShareWatchCookie *>(userdata);
    if (!cookie)
        return;
    HandleDataShareRelease(cookie->State.lock(), cookie->Id, cookie->Generation);
    delete cookie;
}

ScriptDataShareEventView::ScriptDataShareEventView(const std::string *key,
                                                   const void *data,
                                                   size_t size,
                                                   uint64_t version,
                                                   ScriptDataShareEventKind kind,
                                                   uint32_t flags)
    : m_Key(key ? *key : std::string()),
      m_Version(version),
      m_Kind(kind),
      m_Flags(flags) {
    if (m_Kind == ScriptDataShareEventKind::Set && data && size > 0) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        m_Data.assign(bytes, bytes + size);
    }
}

std::string ScriptDataShareEventView::GetKey() const {
    return m_Key;
}

int ScriptDataShareEventView::ReadString(std::string &out) const try {
    out.clear();
    if (IsRemoved())
        return BML_ERROR_NOT_FOUND;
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
    if (IsRemoved())
        return BML_ERROR_NOT_FOUND;
    if (m_Data.size() != 1u || m_Data[0] > 1u)
        return BML_ERROR_TYPE_MISMATCH;
    out = m_Data[0] != 0u;
    return BML_OK;
}

template <typename T>
static int ReadScalarValue(const std::vector<uint8_t> &data, bool removed, T &out) {
    if (removed)
        return BML_ERROR_NOT_FOUND;
    if (data.size() != sizeof(T))
        return BML_ERROR_TYPE_MISMATCH;
    std::memcpy(&out, data.data(), sizeof(T));
    return BML_OK;
}

int ScriptDataShareEventView::ReadInt(int32_t &out) const {
    return ReadScalarValue(m_Data, IsRemoved(), out);
}

int ScriptDataShareEventView::ReadInt64(int64_t &out) const {
    return ReadScalarValue(m_Data, IsRemoved(), out);
}

int ScriptDataShareEventView::ReadUInt(uint32_t &out) const {
    return ReadScalarValue(m_Data, IsRemoved(), out);
}

int ScriptDataShareEventView::ReadUInt64(uint64_t &out) const {
    return ReadScalarValue(m_Data, IsRemoved(), out);
}

int ScriptDataShareEventView::ReadFloat(float &out) const {
    return ReadScalarValue(m_Data, IsRemoved(), out);
}

int ScriptDataShareEventView::ReadDouble(double &out) const {
    return ReadScalarValue(m_Data, IsRemoved(), out);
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
    auto it = state->Watches.find(m_Id);
    if (it == state->Watches.end() || it->second.Generation != m_Generation || it->second.Canceled)
        return false;
    if (it->second.Mode == BML_DATASHARE_WATCH_ONCE) {
        return it->second.ActiveCalls == 0 &&
               !(it->second.CallbackSeen && it->second.QueuedCalls == 0) &&
               !(it->second.ReleaseSeen && it->second.QueuedCalls == 0 &&
                 it->second.ActiveCalls == 0);
    }
    return !it->second.ReleaseSeen;
}

std::string ScriptDataShareHandle::GetKey() const {
    if (Ticket) {
        if (Ticket->Terminal)
            return {};
        ScriptRuntimeAccess access(*Ticket);
        if (access.Code() != BML_OK)
            return {};
    }
    std::shared_ptr<ScriptDataShareServiceState> state = m_State.lock();
    if (!state)
        return {};
    std::lock_guard<std::mutex> guard(state->Mutex);
    if (!state->Active)
        return {};
    auto it = state->Watches.find(m_Id);
    return it != state->Watches.end() && it->second.Generation == m_Generation &&
                   !it->second.Canceled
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
    BML_ModContextHandle ownerHandle = 0;
    BML_DataShareWatch nativeWatch = BML_DATASHARE_INVALID_WATCH;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active)
            return BML_ERROR_INVALID_HANDLE;
        auto it = state->Watches.find(m_Id);
        if (it == state->Watches.end() || it->second.Generation != m_Generation ||
            it->second.Canceled) {
            return BML_ERROR_INVALID_HANDLE;
        }
        if (it->second.Mode == BML_DATASHARE_WATCH_ONCE &&
            (it->second.ActiveCalls > 0 ||
             (it->second.CallbackSeen && it->second.QueuedCalls == 0))) {
            return BML_ERROR_INVALID_HANDLE;
        }
        scope = it->second.Scope;
        ownerHandle = state->OwnerContextHandle;
        nativeWatch = it->second.NativeWatch;
        it->second.NativeWatch = BML_DATASHARE_INVALID_WATCH;
        it->second.Canceled = true;
        if (it->second.Ticket)
            it->second.Ticket->Terminal = true;
        PurgeQueuedCallbacksForEntryLocked(state, m_Id);
        it->second.QueuedCalls = 0;
        RetireWatchEntryLocked(state, m_Id);
    }
    CancelNativeDataShareWatch(scope, ownerHandle, nativeWatch);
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
    if (!Release(nullptr))
        return false;
    try {
        m_State = std::make_shared<ScriptDataShareServiceState>();
    } catch (const std::bad_alloc &) {
        return false;
    }
    try {
        auto scope = contextView ? contextView->RuntimeScope().lock() : nullptr;
        std::lock_guard<std::mutex> guard(m_State->Mutex);
        m_State->Context = context;
        m_State->Owner = owner;
        m_State->Runtime = runtime;
        m_State->ContextView = contextView;
        m_State->OwnerContextHandle = scope ? scope->Context : 0;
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
        for (auto it = state->Watches.begin(); it != state->Watches.end();) {
            it->second.QueuedCalls = 0;
            it->second.Canceled = true;
            it->second.PendingCancel = true;
            if (it->second.Ticket)
                it->second.Ticket->Terminal = true;
            if (it->second.ActiveCalls == 0 && it->second.ReleaseSeen) {
                DetachFunctionReleaseLocked(*state, it->second);
                it = state->Watches.erase(it);
            } else {
                ++it;
            }
        }
    }
    DrainDeferredFunctionReleases(state);
}

static int FinalizeDataShareSubmit(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                   int watchId,
                                   unsigned int generation,
                                   int nativeCode,
                                   BML_DataShareWatch nativeWatch,
                                   uint32_t rawOutcome,
                                   const std::string &scope,
                                   BML_ModContextHandle ownerHandle,
                                   ScriptDataShareWatchCookie *cookie,
                                   ScriptDataShareOutcome &outOutcome) {
    bool deleteCookie = false;
    bool cancelNative = false;
    int resultCode = BML_OK;
    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::Queued;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Watches.find(watchId);
        if (nativeCode != BML_OK) {
            deleteCookie = true;
            if (it != state->Watches.end() && it->second.Generation == generation) {
                DetachFunctionReleaseLocked(*state, it->second);
                state->Watches.erase(it);
            }
            resultCode = nativeCode;
        } else if (rawOutcome == BML_DATASHARE_WATCH_ALREADY_COMPLETED ||
                   nativeWatch == BML_DATASHARE_INVALID_WATCH) {
            if (it != state->Watches.end() && it->second.Generation == generation) {
                if (it->second.CallbackSeen) {
                    outcome = ScriptDataShareOutcome::AlreadyCompleted;
                    resultCode = BML_OK;
                } else {
                    DetachFunctionReleaseLocked(*state, it->second);
                    state->Watches.erase(it);
                    resultCode = BML_ERROR_FAIL;
                }
            } else {
                resultCode = BML_ERROR_FAIL;
            }
        } else {
            if (it == state->Watches.end() || it->second.Generation != generation ||
                it->second.Canceled || !state->Active || !state->Accepting) {
                cancelNative = true;
                if (it != state->Watches.end() && it->second.Generation == generation &&
                    it->second.CallbackSeen) {
                    outcome = ScriptDataShareOutcome::AlreadyCompleted;
                }
                resultCode = BML_ERROR_CANCELLED;
            } else {
                it->second.NativeWatch = nativeWatch;
                outcome = ScriptDataShareOutcome::Queued;
                resultCode = BML_OK;
            }
        }
    }
    if (deleteCookie)
        delete cookie;
    if (cancelNative)
        CancelNativeDataShareWatch(scope, ownerHandle, nativeWatch);
    DrainDeferredFunctionReleases(state);
    if (resultCode == BML_OK)
        outOutcome = outcome;
    return resultCode;
}

static int SubmitNativeDataShareWatch(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                      BML_DataShare *share,
                                      BML_ModContextHandle ownerHandle,
                                      const std::string &scope,
                                      const std::string &key,
                                      uint32_t mode,
                                      bool emitInitial,
                                      int watchId,
                                      unsigned int generation,
                                      std::shared_ptr<ScriptControlTicket> ticket,
                                      ScriptDataShareHandle *&outHandle,
                                      ScriptDataShareOutcome &outOutcome) {
    outHandle = nullptr;
    outOutcome = ScriptDataShareOutcome::AlreadyCompleted;

    auto rollbackEntry = [&]() {
        std::lock_guard<std::mutex> guard(state->Mutex);
        auto it = state->Watches.find(watchId);
        if (it != state->Watches.end() && it->second.Generation == generation) {
            DetachFunctionReleaseLocked(*state, it->second);
            state->Watches.erase(it);
        }
    };

    auto *cookie = new (std::nothrow) ScriptDataShareWatchCookie;
    if (!cookie) {
        rollbackEntry();
        BML_DataShare_Release(share);
        DrainDeferredFunctionReleases(state);
        return BML_ERROR_OUT_OF_MEMORY;
    }
    cookie->State = state;
    cookie->Id = watchId;
    cookie->Generation = generation;

    auto *handle = new (std::nothrow) ScriptDataShareHandle(state, watchId, generation);
    if (!handle) {
        delete cookie;
        rollbackEntry();
        BML_DataShare_Release(share);
        DrainDeferredFunctionReleases(state);
        return BML_ERROR_OUT_OF_MEMORY;
    }
    handle->Ticket = std::move(ticket);

    BML_DataShareWatchDesc desc{};
    desc.StructSize = sizeof(desc);
    desc.Key = key.c_str();
    desc.Mode = mode;
    desc.Execution = BML_DATASHARE_EXEC_GAME_THREAD;
    desc.Flags = BML_DATASHARE_WATCH_FLAG_NONE;
    if (mode == BML_DATASHARE_WATCH_CONTINUOUS) {
        desc.Flags |= BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST;
        if (emitInitial)
            desc.Flags |= BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL;
    }
    desc.Callback = &OnDataShareWatchEvent;
    desc.Release = &ReleaseDataShareWatchCookie;
    desc.UserData = cookie;

    BML_DataShareWatch nativeWatch = BML_DATASHARE_INVALID_WATCH;
    uint32_t rawOutcome = BML_DATASHARE_WATCH_ACTIVE;
    const int nativeCode =
        BML_DataShare_Watch(share, ownerHandle, &desc, &nativeWatch, &rawOutcome);
    BML_DataShare_Release(share);

    const int resultCode = FinalizeDataShareSubmit(
        state, watchId, generation, nativeCode, nativeWatch, rawOutcome,
        scope, ownerHandle, cookie, outOutcome);
    if (resultCode != BML_OK) {
        handle->Release();
        return resultCode;
    }

    outHandle = handle;
    return BML_OK;
}

static int RegisterScriptDataShareWatch(const std::shared_ptr<ScriptDataShareServiceState> &state,
                                        const std::string &scope,
                                        const std::string &key,
                                        asIScriptFunction *callback,
                                        uint32_t mode,
                                        bool emitInitial,
                                        ScriptDataShareHandle *&outHandle,
                                        ScriptDataShareOutcome *outOutcome) {
    outHandle = nullptr;
    if (outOutcome)
        *outOutcome = ScriptDataShareOutcome::AlreadyCompleted;
    if (!state)
        return BML_ERROR_INVALID_HANDLE;

    ScriptMod *owner = nullptr;
    ModContext *context = nullptr;
    BML_ModContextHandle ownerHandle = 0;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Context || !state->Owner || state->OwnerContextHandle == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (!state->Accepting)
            return BML_ERROR_FROZEN;
        owner = state->Owner;
        context = state->Context;
        ownerHandle = state->OwnerContextHandle;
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

    ScriptDataShareWatchEntry entry;
    entry.Key = key;
    entry.Scope = scope;
    entry.Mode = mode;
    callback->AddRef();
    entry.Callback = callback;
    entry.OwnsFunctionRef = true;
    auto authorScope = state->ContextView ? state->ContextView->RuntimeScope().lock() : nullptr;
    auto ticket = std::make_shared<ScriptControlTicket>(authorScope);
    entry.Ticket = ticket;

    int watchId = 0;
    unsigned int generation = 0;
    int preSubmitError = BML_OK;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        if (!state->Active || !state->Accepting) {
            const bool active = state->Active;
            DetachFunctionReleaseLocked(*state, entry);
            preSubmitError = active ? BML_ERROR_FROZEN : BML_ERROR_INVALID_HANDLE;
        } else {
            watchId = state->NextWatchId++;
            entry.Generation = state->NextGeneration++;
            generation = entry.Generation;
            state->Watches.emplace(watchId, std::move(entry));
        }
    }
    if (preSubmitError != BML_OK) {
        BML_DataShare_Release(share);
        DrainDeferredFunctionReleases(state);
        return preSubmitError;
    }

    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::Queued;
    const int resultCode = SubmitNativeDataShareWatch(
        state, share, ownerHandle, scope, key, mode, emitInitial, watchId, generation,
        std::move(ticket), outHandle, outcome);
    if (resultCode == BML_OK && outOutcome)
        *outOutcome = outcome;
    return resultCode;
}

int ScriptDataShareService::RequestOnce(const std::string &scope,
                                        const std::string &key,
                                        asIScriptFunction *callback,
                                        ScriptDataShareHandle *&outHandle,
                                        ScriptDataShareOutcome *outOutcome) {
    return RegisterScriptDataShareWatch(
        m_State, scope, key, callback, BML_DATASHARE_WATCH_ONCE, false, outHandle, outOutcome);
}

int ScriptDataShareService::Watch(const std::string &scope,
                                  const std::string &key,
                                  asIScriptFunction *callback,
                                  bool emitInitial,
                                  ScriptDataShareHandle *&outHandle) {
    return RegisterScriptDataShareWatch(
        m_State, scope, key, callback, BML_DATASHARE_WATCH_CONTINUOUS, emitInitial, outHandle,
        nullptr);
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

bool ScriptDataShareService::Release(ScriptDiagnostic *diagnostic, bool *outRetryable) {
    if (outRetryable)
        *outRetryable = false;
    std::shared_ptr<ScriptDataShareServiceState> releasedState = m_State;
    if (!releasedState)
        return true;

    struct PendingNativeCancel {
        int Id = 0;
        unsigned int Generation = 0;
        std::string Scope;
        BML_ModContextHandle OwnerHandle = 0;
        BML_DataShareWatch NativeWatch = BML_DATASHARE_INVALID_WATCH;
    };

    std::vector<PendingNativeCancel> toCancel;
    ModContext *context = nullptr;
    {
        std::lock_guard<std::mutex> guard(releasedState->Mutex);
        releasedState->Accepting = false;
        releasedState->PendingCallbacks.clear();
        context = releasedState->Context;
        for (auto &[id, entry] : releasedState->Watches) {
            entry.QueuedCalls = 0;
            entry.Canceled = true;
            entry.PendingCancel = true;
            if (entry.Ticket)
                entry.Ticket->Terminal = true;
            if (entry.NativeWatch != BML_DATASHARE_INVALID_WATCH) {
                toCancel.push_back({id, entry.Generation, entry.Scope,
                                    releasedState->OwnerContextHandle, entry.NativeWatch});
            }
        }
    }

    bool anyFailure = false;
    bool allRetryable = true;
    int lastFailureStatus = BML_OK;
    for (const auto &item : toCancel) {
        const int status =
            CancelNativeDataShareWatch(item.Scope, item.OwnerHandle, item.NativeWatch);
        if (status == BML_OK || status == BML_ERROR_NOT_FOUND ||
            status == BML_ERROR_INVALID_HANDLE) {
            std::lock_guard<std::mutex> guard(releasedState->Mutex);
            auto it = releasedState->Watches.find(item.Id);
            if (it != releasedState->Watches.end() && it->second.Generation == item.Generation &&
                it->second.NativeWatch == item.NativeWatch) {
                it->second.NativeWatch = BML_DATASHARE_INVALID_WATCH;
            }
        } else {
            anyFailure = true;
            lastFailureStatus = status;
            const bool itemRetryable =
                status == BML_ERROR_BUSY || status == BML_ERROR_WRONG_THREAD ||
                status == BML_ERROR_UNAVAILABLE;
            allRetryable = allRetryable && itemRetryable;
        }
    }

    if (context && context->IsMainThread())
        (void)context->GetModLoader().Resources().PumpFinalReleases();

    size_t remainingWatches = 0;
    size_t activeCalls = 0;
    size_t awaitingRelease = 0;
    {
        std::lock_guard<std::mutex> guard(releasedState->Mutex);
        for (auto it = releasedState->Watches.begin(); it != releasedState->Watches.end();) {
            auto &entry = it->second;
            if (entry.NativeWatch == BML_DATASHARE_INVALID_WATCH && entry.ActiveCalls == 0 &&
                entry.ReleaseSeen) {
                DetachFunctionReleaseLocked(*releasedState, entry);
                it = releasedState->Watches.erase(it);
            } else {
                ++remainingWatches;
                if (entry.ActiveCalls > 0)
                    ++activeCalls;
                if (!entry.ReleaseSeen)
                    ++awaitingRelease;
                ++it;
            }
        }
        if (remainingWatches == 0)
            releasedState->Active = false;
    }

    DrainDeferredFunctionReleases(releasedState);

    if (remainingWatches > 0) {
        if (!anyFailure) {
            anyFailure = true;
            allRetryable = true;
        }
        if (outRetryable)
            *outRetryable = anyFailure && allRetryable;
        if (diagnostic) {
            std::string message = "Failed to release " + std::to_string(remainingWatches) +
                                  " DataShare watch(es)";
            if (lastFailureStatus != BML_OK) {
                message += " (cancel status=" + std::to_string(lastFailureStatus) + ")";
            } else if (activeCalls > 0) {
                message += " (" + std::to_string(activeCalls) + " callback(s) in flight)";
            } else if (awaitingRelease > 0) {
                message += " (" + std::to_string(awaitingRelease) + " awaiting native release)";
            }
            message += ".";
            *diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Unload, std::move(message));
        }
        return false;
    }

    m_State.reset();
    return true;
}

size_t ScriptDataShareService::GetActiveCount() const {
    if (!m_State)
        return 0;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    if (!m_State->Active)
        return 0;
    size_t count = 0;
    for (const auto &entry : m_State->Watches) {
        if (!entry.second.Canceled &&
            !(entry.second.ReleaseSeen && entry.second.QueuedCalls == 0 &&
              entry.second.ActiveCalls == 0)) {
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
    for (const auto &entry : m_State->Watches) {
        if (entry.second.QueuedCalls > 0)
            queuedCalls += static_cast<size_t>(entry.second.QueuedCalls);
    }
    return std::max(m_State->PendingCallbacks.size(), queuedCalls);
}

#ifdef BML_TEST
void ScriptDataShareService::SetTestOwnerContextHandle(BML_ModContextHandle handle) {
    if (!m_State)
        return;
    std::lock_guard<std::mutex> guard(m_State->Mutex);
    m_State->OwnerContextHandle = handle;
}

static ScriptDataShareHandle *AddTestWatchForReleaseImpl(
    const std::shared_ptr<ScriptDataShareServiceState> &state,
    const std::string &key,
    std::function<void(const ScriptDataShareEventView &)> callback,
    uint32_t mode,
    bool emitInitial,
    const std::string &scope,
    ScriptDataShareOutcome *outOutcome,
    int *outCode,
    BML_ModContextHandle ownerContextHandle) {
    if (outOutcome)
        *outOutcome = ScriptDataShareOutcome::AlreadyCompleted;
    if (outCode)
        *outCode = BML_ERROR_INVALID_PARAMETER;
    if (!state || key.empty())
        return nullptr;

    BML_DataShare *share = BML_GetDataShare(scope.empty() ? nullptr : scope.c_str());
    if (!share) {
        if (outCode)
            *outCode = BML_ERROR_UNAVAILABLE;
        return nullptr;
    }

    ScriptDataShareWatchEntry entry;
    entry.Key = key;
    entry.Scope = scope;
    entry.Mode = mode;
    entry.TestCallback = callback
        ? std::move(callback)
        : std::function<void(const ScriptDataShareEventView &)>{
              [](const ScriptDataShareEventView &) {}};

    int watchId = 0;
    unsigned int generation = 0;
    BML_ModContextHandle ownerHandle = 0;
    {
        std::lock_guard<std::mutex> guard(state->Mutex);
        state->Active = true;
        state->Accepting = true;
        if (ownerContextHandle != 0)
            state->OwnerContextHandle = ownerContextHandle;
        ownerHandle = state->OwnerContextHandle;
        watchId = state->NextWatchId++;
        entry.Generation = state->NextGeneration++;
        generation = entry.Generation;
        state->Watches.emplace(watchId, std::move(entry));
    }

    ScriptDataShareHandle *handle = nullptr;
    ScriptDataShareOutcome outcome = ScriptDataShareOutcome::Queued;
    const int code = SubmitNativeDataShareWatch(
        state, share, ownerHandle, scope, key, mode, emitInitial, watchId, generation,
        nullptr, handle, outcome);
    if (outCode)
        *outCode = code;
    if (code != BML_OK)
        return nullptr;
    if (outOutcome)
        *outOutcome = outcome;
    return handle;
}

ScriptDataShareHandle *ScriptDataShareService::AddTestRequestForRelease(
    const std::string &key,
    std::function<void(const ScriptDataShareEventView &)> callback,
    const std::string &scope,
    ScriptDataShareOutcome *outOutcome,
    int *outCode,
    BML_ModContextHandle ownerContextHandle) {
    return AddTestWatchForReleaseImpl(
        m_State, key, std::move(callback), BML_DATASHARE_WATCH_ONCE, false,
        scope, outOutcome, outCode, ownerContextHandle);
}

ScriptDataShareHandle *ScriptDataShareService::AddTestWatchForRelease(
    const std::string &key,
    std::function<void(const ScriptDataShareEventView &)> callback,
    bool emitInitial,
    const std::string &scope,
    int *outCode,
    BML_ModContextHandle ownerContextHandle) {
    return AddTestWatchForReleaseImpl(
        m_State, key, std::move(callback), BML_DATASHARE_WATCH_CONTINUOUS, emitInitial,
        scope, nullptr, outCode, ownerContextHandle);
}
#endif

} // namespace BML
