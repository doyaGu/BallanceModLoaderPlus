#ifndef BML_SCRIPT_EVENT_SERVICE_H
#define BML_SCRIPT_EVENT_SERVICE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include "ScriptCallbackEvents.h"
#include "ScriptRuntimeScope.h"

class ModContext;
class asIScriptFunction;

namespace BML {

class ScriptMod;
class ScriptModContextView;
class ScriptModRuntime;
class ScriptEventServiceState;

enum class ScriptEventChannelId {
    GameEvent = 0,
    CheatChanged = 1,
    LoadObject = 2,
    LoadScript = 3,
    Command = 4,
    ConfigChanged = 5,
    Physicalize = 6,
    Unphysicalize = 7,
    Count
};

class ScriptEventHandle {
public:
    ScriptEventHandle() = default;
    ScriptEventHandle(std::weak_ptr<ScriptEventServiceState> state,
                      ScriptEventChannelId channel,
                      std::uint64_t id,
                      std::uint64_t generation);

    void AddRef();
    void Release();
    bool IsValid() const;
    int Cancel();

    std::shared_ptr<ScriptControlTicket> Ticket;

private:
    int m_RefCount = 1;
    std::weak_ptr<ScriptEventServiceState> m_State;
    ScriptEventChannelId m_Channel = ScriptEventChannelId::GameEvent;
    std::uint64_t m_Id = 0;
    std::uint64_t m_Generation = 0;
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
    bool Release();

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

    bool DispatchGameEvent(ScriptGameEvent event);
    bool DispatchCheatChanged(const ScriptCheatEventView &event);
    bool DispatchLoadObject(const ScriptLoadObjectEventView &event);
    bool DispatchLoadScript(const ScriptLoadScriptEventView &event);
    bool DispatchCommand(const ScriptCommandEventView &event);
    bool DispatchConfigChanged(const ScriptConfigEventView &event);
    bool DispatchPhysicalize(const ScriptPhysicalizeEventView &event);
    bool DispatchUnphysicalize(const ScriptObjectEventView &event);

    bool HasRegisteredDelegate(const asIScriptFunction *callback) const;
    size_t GetListenerCount() const;

#ifdef BML_TEST
    int AddTestGameEventListener(ScriptGameEvent event,
                                 bool wildcard,
                                 std::function<void()> callback,
                                 ScriptEventHandle *&outHandle);
#endif

private:
    std::shared_ptr<ScriptEventServiceState> m_State;
};

} // namespace BML

#endif // BML_SCRIPT_EVENT_SERVICE_H
