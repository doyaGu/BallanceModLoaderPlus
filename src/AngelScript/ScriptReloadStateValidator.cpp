#include "ScriptReloadStateValidator.h"

#include <utility>

#include "Loader/ModContext.h"
#include "ScriptStateMigration.h"

namespace BML {

ScriptReloadStateValidator::ScriptReloadStateValidator(
    ScriptMod &mod, ScriptModReloadCandidate::State &state)
    : m_Mod(mod), m_State(state) {
}

bool ScriptReloadStateValidator::FailWithDiagnostic(ScriptDiagnostic diagnostic,
                                                    std::vector<ScriptModReloadDiagnosticField> fields,
                                                    Failure &failure,
                                                    bool rewriteSnapshotPaths) {
    if (rewriteSnapshotPaths)
        RewriteReloadSnapshotDiagnosticPaths(m_State.Snapshot, diagnostic);
    failure = Failure();
    failure.Diagnostic = diagnostic;
    failure.Fields = std::move(fields);
    failure.PublishDiagnostic = true;
    return false;
}

bool ScriptReloadStateValidator::FailWithMessage(const ScriptDiagnostic &diagnostic,
                                                 std::vector<ScriptModReloadDiagnosticField> fields,
                                                 Failure &failure) {
    failure = Failure();
    failure.Diagnostic = diagnostic;
    failure.Fields = std::move(fields);
    failure.Message = diagnostic.Message;
    failure.PublishDiagnostic = false;
    return false;
}

bool ScriptReloadStateValidator::Validate(bool strict,
                                          ScriptReloadStateValidation &validation,
                                          Failure &failure) {
    validation = ScriptReloadStateValidation();
    failure = Failure();

    CKContext *context = m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr;
    ScriptDiagnostic stateDiagnostic;
    ScriptStateMigration::HookDeclarations current;
    if (m_Mod.m_State.IsLoaded() &&
        !ScriptStateMigration::InspectHookDeclarations(
            context, m_Mod.m_Runtime, m_Mod.m_Definition.ClassNamespace,
            m_Mod.m_Definition.ClassName, strict, current, stateDiagnostic)) {
        return FailWithDiagnostic(
            stateDiagnostic,
            BuildStateMigrationFailureFields("state hooks", "inspect_current", false, false, true),
            failure);
    }
    validation.CurrentSavesState = current.Save;
    if (current.Save && !current.Restore) {
        const ScriptDiagnostic diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime,
            "Script hot reload state migration is unsafe: current runtime declares SaveState(StateBag@) "
            "but does not declare RestoreState(StateBag@); rollback could not restore saved state.");
        return FailWithMessage(
            diagnostic,
            {{"boundary", "state_migration"},
             {"required", "RestoreState(StateBag@)"},
             {"action", "add_restore_hook_or_remove_SaveState"}},
            failure);
    }

    ScriptStateMigration::HookDeclarations candidate;
    if ((strict || current.Save) &&
        !ScriptStateMigration::InspectHookDeclarations(
            context, m_State.CandidateRuntime, m_State.CandidateDefinition.ClassNamespace,
            m_State.CandidateDefinition.ClassName, strict, candidate, stateDiagnostic)) {
        return FailWithDiagnostic(
            stateDiagnostic,
            BuildStateMigrationFailureFields("state hooks", "inspect_candidate", false, false, true),
            failure, true);
    }
    if (current.Save && !candidate.Restore && !candidate.Migrate) {
        const ScriptDiagnostic diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime,
            "Script hot reload state migration is unsafe: current runtime declares SaveState(StateBag@), "
            "but the candidate does not declare RestoreState(StateBag@) or MigrateState(fromVersion, StateBag@).");
        return FailWithMessage(
            diagnostic,
            {{"boundary", "state_migration"},
             {"required", "RestoreState(StateBag@) or MigrateState(fromVersion, StateBag@)"},
             {"action", "add_candidate_restore_hook"}},
            failure);
    }
    validation.CheckedSignatures = strict;
    return true;
}

} // namespace BML
