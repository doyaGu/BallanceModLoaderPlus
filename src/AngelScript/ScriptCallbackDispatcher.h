#ifndef BML_SCRIPTCALLBACKDISPATCHER_H
#define BML_SCRIPTCALLBACKDISPATCHER_H

#include <functional>
#include <string>
#include <vector>

#include "CKAll.h"
#include "ScriptApiSurface.h"
#include "ScriptDiagnostic.h"

class CKAngelScriptMethod;

namespace BML {

class ScriptEventService;
class ScriptModContextView;
class ScriptModRuntime;
class ScriptUiFrameView;
struct ScriptModTestAccess;

class ScriptCallbackDispatcher {
public:
    void Bind(CKContext *context, ScriptModRuntime &runtime, ScriptModContextView &contextView);
    bool Cache(ScriptDiagnostic &diagnostic);
    bool Release(ScriptDiagnostic *diagnostic = nullptr, bool *outRetryable = nullptr);

    bool HasCallback(ScriptCallbackId id) const;
    bool HasOnProcess() const { return HasCallback(ScriptCallbackOnProcess); }
    bool HasOnRender() const { return HasCallback(ScriptCallbackOnRender); }
    bool HasEntryGUI() const { return m_EntryGuiMethod != nullptr; }
    void GetCallbackNames(std::vector<std::string> &out) const;
    bool ValidateEntryGUI(const std::string &entryTypeName, std::string &outError) const;
    bool DiscoverEntryGUI(
        const ScriptEventService *events,
        const std::string &entryTypeName,
        bool &outFound,
        bool &outTakesFrame,
        std::string &outError,
        const std::function<void(const ScriptDiagnostic &)> &reportWarning) const;
    bool BindEntryGUI(bool takesFrame, ScriptDiagnostic &diagnostic);
    bool CallEntryGUI(ScriptUiFrameView *frameView, ScriptDiagnostic &diagnostic);
    void DiagnoseLegacyEventMethods(
        const ScriptEventService *events,
        const std::string &entryTypeName,
        const std::function<void(const ScriptDiagnostic &)> &report) const;

    bool CallOnLoad(ScriptDiagnostic &diagnostic);
    bool CallOnUnload(ScriptDiagnostic &diagnostic);
    bool CallOnProcess(ScriptDiagnostic &diagnostic);
    bool CallRender(CK_RENDER_FLAGS flags, ScriptDiagnostic &diagnostic);

private:
    friend struct ScriptModTestAccess;

    bool IsBound() const;
    bool RequireBound(ScriptDiagnostic &diagnostic) const;
    bool CallContextOnly(ScriptCallbackId id, ScriptDiagnostic &diagnostic);
    bool CallWithEvent(ScriptCallbackId id, void *eventView, ScriptDiagnostic &diagnostic);

    CKContext *m_Context = nullptr;
    ScriptModRuntime *m_Runtime = nullptr;
    ScriptModContextView *m_ContextView = nullptr;
    CKAngelScriptMethod *m_Methods[ScriptCallbackCount] = {};
    CKAngelScriptMethod *m_EntryGuiMethod = nullptr;
    void *m_EntryScriptObject = nullptr;
    bool m_EntryGuiTakesFrame = false;
};

} // namespace BML

#endif
