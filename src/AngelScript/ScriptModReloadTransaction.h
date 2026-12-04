#ifndef BML_SCRIPTMODRELOADTRANSACTION_H
#define BML_SCRIPTMODRELOADTRANSACTION_H

#include <string>
#include <vector>

#include "ScriptModReloadCandidateInternal.h"

namespace BML {

class ScriptModReloadTransaction final {
public:
    struct Failure {
        ScriptDiagnostic Diagnostic;
        std::vector<ScriptModReloadDiagnosticField> Fields;
        bool PublishDiagnostic = false;
        bool RetryLater = false;
    };

    ScriptModReloadTransaction(ScriptMod &mod, ScriptModReloadCandidate &candidate);
    ScriptModReloadTransaction(ScriptMod &mod, ScriptModReloadCandidate::State &state);

    bool CaptureStateForCommit(ScriptStateBagHandle &savedState, Failure &failure);
    bool PromoteFailedPlaceholder(Failure &failure);
    bool InstallPreparedRuntimeForCommit(Failure &failure);
    bool RestoreFailedPlaceholderAfterRejectedRecovery(const std::string &candidateId);
    void RestoreRetainedRuntimeForRollback();
    bool RestoreCommittedRuntimeToRetained(const ScriptModEntry &committedEntry, Failure &failure);
    bool LoadRuntimeForPhase(ScriptModReloadPhase phase,
                             bool failedLoadRecovery,
                             ScriptStateBag *restoreState,
                             const std::string &restoreFromVersion,
                             bool migrateState,
                             std::vector<ScriptModReloadDiagnosticField> *failureFields,
                             bool stageActivation = true);

private:
    bool DeactivateCurrentRuntime(Failure &failure);
    bool ReleaseCurrentRuntime(Failure &failure);
    void RetainCurrentRuntime();
    void InstallPreparedRuntime();
    void RestoreRetainedRuntime();
    void RemoveCommittedStaging(const ScriptModEntry &committedEntry);

    ScriptMod &m_Mod;
    ScriptModReloadCandidate::State &m_State;
};

} // namespace BML

#endif
