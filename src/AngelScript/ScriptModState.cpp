#include "ScriptModState.h"

namespace BML {

void ScriptModState::MarkLoaded(bool loaded) {
    if (loaded && (m_PartiallyReleased || m_DispatchDisabled))
        return;
    m_State.MarkLoaded(loaded);
}

void ScriptModState::Record(const ScriptDiagnostic &diagnostic) {
    m_LastDiagnostic = diagnostic;
    m_LastDiagnosticText = FormatScriptDiagnostic(diagnostic);
}

void ScriptModState::Fail(const ScriptDiagnostic &diagnostic) {
    m_State.Fail();
    Record(diagnostic);
}

void ScriptModState::ClearFailure() {
    if (m_PartiallyReleased || m_DispatchDisabled) {
        return;
    }
    m_State.ClearFailure();
    m_LastDiagnostic = ScriptDiagnostic();
    m_LastDiagnosticText.clear();
}

void ScriptModState::MarkPartiallyReleased(ScriptRecoveryAction action,
                                           const ScriptDiagnostic &diagnostic) {
    m_PartiallyReleased = true;
    m_DispatchDisabled = true;
    m_RecoveryAction = action == ScriptRecoveryAction::None ? ScriptRecoveryAction::RestartRequired
                                                            : action;
    m_PartialReleaseReason = FormatScriptDiagnostic(diagnostic);
    if (m_PartialReleaseReason.empty())
        m_PartialReleaseReason = "Script runtime services or method handles failed to release cleanly.";
    m_State.MarkLoaded(false);
    m_State.Fail();
    Record(diagnostic);
}

void ScriptModState::ClearPartiallyReleased() {
    m_PartiallyReleased = false;
    m_DispatchDisabled = false;
    m_RecoveryAction = ScriptRecoveryAction::None;
    m_PartialReleaseReason.clear();
}

void ScriptModState::DisableDispatch() {
    m_DispatchDisabled = true;
    m_State.MarkLoaded(false);
}

} // namespace BML
