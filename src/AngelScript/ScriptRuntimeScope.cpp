#include "ScriptRuntimeScope.h"
#include "ScriptMod.h"
#include "ScriptModRuntime.h"

namespace BML {
ScriptRuntimeScope::~ScriptRuntimeScope() {
    for (ScriptView *view : OwnedViews) {
        if (view)
            view->Release();
    }
    OwnedViews.clear();
    Log = {};
    Config = {};
    Input = {};
    Events = {};
    Timers = {};
    Commands = {};
    HUD = {};
    Menu = {};
    Gameplay = {};
    Scene = {};
    Speedrun = {};
    Time = {};
    Mods = {};
    Resources = {};
    Engine = {};
    Physics = {};
    Text = {};
    Behavior = {};
}

void ScriptRuntimeAccess::Enter(BML_ModHandle owner) {
    if (!m_Context)
        return;
    if (!m_Context->IsMainThread()) {
        m_Code = BML_ERROR_WRONG_THREAD;
        return;
    }
    m_Gate = m_Context->GetModLoader().EnterModCall();
    m_Owner = ScriptModRuntime::GetCurrentScriptMod();
    if (!m_Owner || m_Context->GetModLoader().GetModGeneration(&m_Owner->Registration()) != owner) {
        m_Code = BML_ERROR_ACCESS_DENIED;
        return;
    }
    m_Code = BML_OK;
}

void ScriptRuntimeAccess::Lock(const std::weak_ptr<ScriptRuntimeScope> &scope) {
    if (m_Code != BML_OK)
        return;
    m_Scope = scope.lock();
    if (!m_Scope || !m_Scope->Active ||
        m_Owner->BorrowContextView()->RuntimeScope().lock() != m_Scope) {
        m_Code = BML_ERROR_INVALID_HANDLE;
        return;
    }
    if (m_Scope->Context == 0) {
        m_Code = BML_ERROR_INVALID_HANDLE;
        return;
    }
    const int leaseStatus = m_Context->GetModLoader().Resources().TryAcquireOwnerLease(
        m_Scope->Context, /*allowFrozen=*/true, m_OwnerLease);
    if (leaseStatus != BML_OK) {
        m_Code = leaseStatus;
        return;
    }
}

int ScriptRuntimeAccess::CheckMutatingAdmission() const noexcept {
    if (m_Code != BML_OK)
        return m_Code;
    if (!m_Scope || !m_Scope->Accepting || m_OwnerLease.IsFrozen())
        return BML_ERROR_FROZEN;
    if (m_Owner) {
        switch (m_Owner->GetReloadPhase()) {
        case ScriptModReloadPhase::Unload:
        case ScriptModReloadPhase::Cleanup:
        case ScriptModReloadPhase::SaveState:
        case ScriptModReloadPhase::MigrateState:
        case ScriptModReloadPhase::RestoreState:
            return BML_ERROR_FROZEN;
        default:
            break;
        }
    }
    return BML_OK;
}

ScriptRuntimeAccess::ScriptRuntimeAccess(const std::weak_ptr<ScriptRuntimeScope> &scope) {
    // Immutable owner identity must remain available when a weak state expires.
    // Ordinary views keep it separately via their control ticket.
    const auto state = scope.lock();
    Enter(state ? state->Owner : 0);
    if (!state && m_Code == BML_ERROR_ACCESS_DENIED && m_Owner)
        m_Code = BML_ERROR_INVALID_HANDLE;
    Lock(scope);
}

ScriptRuntimeAccess::ScriptRuntimeAccess(const ScriptModContextView &view) {
    Enter(view.RuntimeOwner());
    Lock(view.RuntimeScope());
}

ScriptRuntimeAccess::ScriptRuntimeAccess(const ScriptControlTicket &ticket, bool ending) {
    (void)ending;
    Enter(ticket.Owner);
    if (m_Code == BML_OK && ticket.Terminal) {
        m_Code = BML_ERROR_INVALID_HANDLE;
        return;
    }
    Lock(ticket.Scope);
}

bool RetireScriptRuntime(std::shared_ptr<ScriptRuntimeScope> &scope,
                         bool *outRetryable,
                         std::string *outDiagnostic) {
    if (outRetryable)
        *outRetryable = true;
    if (outDiagnostic)
        outDiagnostic->clear();
    if (!scope)
        return true;
    scope->Active = false;
    scope->Accepting = false;
    bool retryable = true;
    int lastError = BML_OK;
    ModContextLease context;
    if (context && scope->Context != 0)
        context->GetModLoader().Resources().FreezeOwner(scope->Context);
    if (context) {
        if (auto *owner = context->GetModLoader().ResolveModHandle(scope->Owner)) {
            context->GetConfigApi().CleanupOwner(*owner);
            auto &blocks = scope->Blocks;
            for (auto it = blocks.begin(); it != blocks.end();) {
                const int code = context->GetInputApi().ReleaseBlock(*context, *owner, it->first);
                if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE) {
                    it->second->Terminal = true;
                    it = blocks.erase(it);
                } else {
                    lastError = code;
                    retryable = retryable && (code == BML_ERROR_UNAVAILABLE || code == BML_ERROR_BUSY);
                    ++it;
                }
            }
        } else if (!scope->Blocks.empty()) {
            lastError = BML_ERROR_INVALID_HANDLE;
            retryable = false;
        }
    } else if (!scope->Blocks.empty()) {
        lastError = BML_ERROR_UNAVAILABLE;
        retryable = false;
    }
    if (!scope->Blocks.empty()) {
        if (outRetryable)
            *outRetryable = retryable;
        if (outDiagnostic) {
            *outDiagnostic = "Failed to release " + std::to_string(scope->Blocks.size()) +
                             " script input block(s) (status " + std::to_string(lastError) + ").";
        }
        return false;
    }
    if (!context && scope->Context != 0) {
        if (outRetryable)
            *outRetryable = false;
        if (outDiagnostic) {
            *outDiagnostic = "Script context capability cannot be retired because ModContext is unavailable.";
        }
        return false;
    }
    if (context && scope->Context != 0 &&
        !context->GetModLoader().RetireModContext(scope->Context)) {
        if (outRetryable)
            *outRetryable = true;
        if (outDiagnostic) {
            *outDiagnostic = "Script context capability still has active host leases.";
        }
        return false;
    }
    scope.reset();
    return true;
}
} // namespace BML
