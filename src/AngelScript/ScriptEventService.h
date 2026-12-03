#ifndef BML_SCRIPT_EVENT_SERVICE_H
#define BML_SCRIPT_EVENT_SERVICE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "BML/Events.h"
#include "ScriptCallbackEvents.h"
#include "ScriptRuntimeScope.h"

class ModContext;
class asIScriptFunction;

namespace BML {

struct ScriptDiagnostic;
class ScriptMod;
class ScriptModContextView;
class ScriptModRuntime;
class ScriptEventServiceState;

class ScriptEventHandle {
public:
    ScriptEventHandle() = default;
    ScriptEventHandle(std::weak_ptr<ScriptEventServiceState> state, BML_EventHandle hostHandle);

    void AddRef();
    void Release();
    bool IsValid() const;
    int Cancel();

    std::shared_ptr<ScriptControlTicket> Ticket;

private:
    int m_RefCount = 1;
    std::weak_ptr<ScriptEventServiceState> m_State;
    BML_EventHandle m_HostHandle = BML_EVENT_INVALID_HANDLE;
};

class ScriptEventService {
public:
    ScriptEventService();
    ~ScriptEventService();

    ScriptEventService(const ScriptEventService &) = delete;
    ScriptEventService &operator=(const ScriptEventService &) = delete;

    bool Bind(ModContext *context,
              ScriptMod *owner,
              ScriptModRuntime *runtime,
              ScriptModContextView *contextView);
    void Freeze();
    bool Release(bool *outRetryable = nullptr, std::string *outDiagnostic = nullptr);

    int On(ScriptGameEvent event, asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnAnyGameEvent(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnCheatChanged(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnLoadObject(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnLoadScript(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnCommand(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnPreCommand(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnPostCommand(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnConfigChanged(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnPhysicalize(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnUnphysicalize(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int OnGUI(asIScriptFunction *callback, ScriptEventHandle *&outHandle);
    int RegisterEntryGUI(std::function<bool(ScriptUiFrameView *, ScriptDiagnostic &)> invoker);

    bool HasRegisteredDelegate(const asIScriptFunction *callback) const;
    bool HasRegisteredGUIDelegate(const asIScriptFunction *callback,
                                  const void *expectedObject = nullptr) const;
    size_t GetListenerCount() const;

#ifdef BML_TEST
    int AddTestGameEventListener(ScriptGameEvent event,
                                 bool wildcard,
                                 std::function<void()> callback,
                                 ScriptEventHandle *&outHandle);
    bool DispatchGameEvent(ScriptGameEvent event);
    int AddTestGUIListener(std::function<void()> callback, ScriptEventHandle *&outHandle);
    bool DispatchGUI(const BML_GUIEvent &event);
#endif

private:
    std::shared_ptr<ScriptEventServiceState> m_State;
};

} // namespace BML

#endif // BML_SCRIPT_EVENT_SERVICE_H
