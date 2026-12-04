#ifndef BML_SCRIPT_RUNTIME_SCOPE_H
#define BML_SCRIPT_RUNTIME_SCOPE_H

#include <memory>
#include <optional>
#include <vector>

#include "Loader/ModContext.h"
#include "CKAngelScriptAdapter.h"

class asIScriptEngine;

namespace BML {
class ScriptMod;
class ScriptRegistrationContext;
class ScriptModContextView;
class ScriptLogView;
class ScriptConfigView;
class ScriptInputView;
class ScriptEventsView;
class ScriptTimersView;
class ScriptCommandsView;
class ScriptHudView;
class ScriptMenuView;
class ScriptGameplayView;
class ScriptSceneView;
class ScriptSpeedrunView;
class ScriptTimeView;
class ScriptModsView;
class ScriptResourcesView;
class ScriptEngineView;
class ScriptPhysicsView;
class ScriptTextView;
class ScriptBehaviorView;
struct ScriptControlTicket;

struct ScriptRuntimeScope;

struct ScriptControlTicket {
    explicit ScriptControlTicket(const std::shared_ptr<ScriptRuntimeScope> &scope);

    const BML_ModHandle Owner;
    bool Terminal = false;
    std::weak_ptr<ScriptRuntimeScope> Scope;
};

class ScriptView {
public:
    explicit ScriptView(const std::shared_ptr<ScriptRuntimeScope> &scope) : Ticket(scope) {}
    void AddRef() { ++m_References; }
    void Release() {
        if (!--m_References)
            delete this;
    }
    bool IsValid() const;
    virtual ~ScriptView() = default;
    ScriptControlTicket Ticket;

private:
    unsigned m_References = 1;
};

template <class T>
struct ScriptViewHolder {
    T *Typed = nullptr;
    ScriptView *Base = nullptr;

    T *operator->() const noexcept { return Typed; }
    explicit operator bool() const noexcept { return Typed != nullptr; }
    T *Get() const noexcept { return Typed; }
    T *Retain() const noexcept {
        if (Base)
            Base->AddRef();
        return Typed;
    }
};

// One physical Bind, independent of public diagnostic generation counters.
// Views and control tickets borrow it; only ScriptMod owns its lifetime.
struct ScriptRuntimeScope {
    ~ScriptRuntimeScope();
    BML_ModHandle Owner = 0;
    BML_ModContextHandle Context = 0;
    bool Active = true;
    bool Accepting = true;
    ScriptViewHolder<ScriptLogView> Log;
    ScriptViewHolder<ScriptConfigView> Config;
    ScriptViewHolder<ScriptInputView> Input;
    ScriptViewHolder<ScriptEventsView> Events;
    ScriptViewHolder<ScriptTimersView> Timers;
    ScriptViewHolder<ScriptCommandsView> Commands;
    ScriptViewHolder<ScriptHudView> HUD;
    ScriptViewHolder<ScriptMenuView> Menu;
    ScriptViewHolder<ScriptGameplayView> Gameplay;
    ScriptViewHolder<ScriptSceneView> Scene;
    ScriptViewHolder<ScriptSpeedrunView> Speedrun;
    ScriptViewHolder<ScriptTimeView> Time;
    ScriptViewHolder<ScriptModsView> Mods;
    ScriptViewHolder<ScriptResourcesView> Resources;
    ScriptViewHolder<ScriptEngineView> Engine;
    ScriptViewHolder<ScriptPhysicsView> Physics;
    ScriptViewHolder<ScriptTextView> Text;
    ScriptViewHolder<ScriptBehaviorView> Behavior;
    std::vector<ScriptView *> OwnedViews;
    std::optional<bool> KeyboardRepetition;
    std::vector<std::pair<BML_InputBlockHandle, std::shared_ptr<ScriptControlTicket>>> Blocks;
};

inline ScriptControlTicket::ScriptControlTicket(const std::shared_ptr<ScriptRuntimeScope> &scope)
    : Owner(scope ? scope->Owner : 0), Scope(scope) {}

// Keeps both the context lease and invocation gate through the complete call.
class ScriptRuntimeAccess {
public:
    explicit ScriptRuntimeAccess(const std::weak_ptr<ScriptRuntimeScope> &scope);
    explicit ScriptRuntimeAccess(const ScriptModContextView &view);
    explicit ScriptRuntimeAccess(const ScriptControlTicket &ticket, bool ending = false);

    int Code() const { return m_Code; }
    int CheckMutatingAdmission() const noexcept;

    ModContext &Context() const { return *m_Context; }

    ScriptMod &Owner() const { return *m_Owner; }

    BML_ModContextHandle Handle() const { return m_Scope->Context; }

    const std::shared_ptr<ScriptRuntimeScope> &Scope() const { return m_Scope; }

private:
    void Enter(BML_ModHandle owner);
    void Lock(const std::weak_ptr<ScriptRuntimeScope> &scope);
    ModContextLease m_Context;
    ModCallFrame::CallScope m_Gate;
    ModResourceRegistry::OwnerLease m_OwnerLease;
    std::shared_ptr<ScriptRuntimeScope> m_Scope;
    ScriptMod *m_Owner = nullptr;
    int m_Code = BML_ERROR_FROZEN;
};

inline bool ScriptView::IsValid() const {
    return ScriptRuntimeAccess(Ticket).Code() == BML_OK;
}

bool BindScriptRuntime(ScriptMod &owner,
                       std::shared_ptr<ScriptRuntimeScope> &scope,
                       bool staged = false);
bool RetireScriptRuntime(std::shared_ptr<ScriptRuntimeScope> &scope,
                         bool *outRetryable = nullptr,
                         std::string *outDiagnostic = nullptr);
int CopyBytesToScriptArray(const CKAngelScriptAdapter::Api &api, void *array,
                           const std::vector<uint8_t> &bytes);
} // namespace BML
#endif
