#ifndef BML_SCRIPTMODSTATE_H
#define BML_SCRIPTMODSTATE_H

#include <string>

#include "ScriptDiagnostic.h"
#include "Loader/ModState.h"

namespace BML {

enum class ScriptRecoveryAction {
    None = 0,
    RetryCleanup = 1,
    RestartRequired = 2,
};

inline const char *ScriptRecoveryActionName(ScriptRecoveryAction action) noexcept {
    switch (action) {
    case ScriptRecoveryAction::RetryCleanup:
        return "retry_cleanup";
    case ScriptRecoveryAction::RestartRequired:
        return "restart_required";
    case ScriptRecoveryAction::None:
    default:
        return "none";
    }
}

class ScriptModState {
public:
    bool IsLoaded() const { return m_State.IsLoaded(); }
    bool IsFailed() const { return m_State.IsFailed(); }
    bool IsPartiallyReleased() const { return m_PartiallyReleased; }
    bool IsDispatchDisabled() const { return m_DispatchDisabled; }
    ScriptRecoveryAction GetRecoveryAction() const { return m_RecoveryAction; }
    const std::string &GetPartialReleaseReason() const { return m_PartialReleaseReason; }
    const ScriptDiagnostic &GetLastDiagnostic() const { return m_LastDiagnostic; }
    const std::string &GetLastDiagnosticText() const { return m_LastDiagnosticText; }

    void MarkLoaded(bool loaded);
    void Record(const ScriptDiagnostic &diagnostic);
    void Fail(const ScriptDiagnostic &diagnostic);
    void ClearFailure();
    void MarkPartiallyReleased(ScriptRecoveryAction action, const ScriptDiagnostic &diagnostic);
    void ClearPartiallyReleased();
    void DisableDispatch();

private:
    ModAdmissionState m_State;
    bool m_PartiallyReleased = false;
    bool m_DispatchDisabled = false;
    ScriptRecoveryAction m_RecoveryAction = ScriptRecoveryAction::None;
    std::string m_PartialReleaseReason;
    ScriptDiagnostic m_LastDiagnostic;
    std::string m_LastDiagnosticText;
};

} // namespace BML

#endif
