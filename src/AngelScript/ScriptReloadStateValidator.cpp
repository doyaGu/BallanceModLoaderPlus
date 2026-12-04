#include "ScriptReloadStateValidator.h"

#include <new>
#include <utility>

#include "Loader/ModContext.h"
#include "ScriptRuntimeScope.h"
#include "ScriptStateMigration.h"

namespace BML {

namespace {

struct DryRunRegistrationSnapshot {
    size_t Events = 0;
    size_t Timers = 0;
    size_t Commands = 0;
    size_t MenuPages = 0;
    size_t DataShare = 0;
    size_t Imc = 0;
    size_t HookBlocks = 0;
    size_t Behaviors = 0;
    size_t HostRegistrations = 0;

    bool operator==(const DryRunRegistrationSnapshot &other) const noexcept {
        return Events == other.Events && Timers == other.Timers && Commands == other.Commands &&
               MenuPages == other.MenuPages && DataShare == other.DataShare && Imc == other.Imc &&
               HookBlocks == other.HookBlocks && Behaviors == other.Behaviors &&
               HostRegistrations == other.HostRegistrations;
    }
};

DryRunRegistrationSnapshot CaptureRegistrations(const ScriptMod &mod) {
    return {
        mod.GetActiveEventListenerCount(),
        mod.GetActiveTimerCount(),
        mod.GetActiveCommandCount(),
        mod.GetActiveMenuPageCount(),
        mod.GetActiveDataShareRequestCount(),
        mod.GetActiveImcOperationCount(),
        mod.GetActiveHookBlockCount(),
        mod.GetActiveBehaviorCount(),
        mod.GetHostRegistrationCount(),
    };
}

} // namespace

ScriptReloadStateValidator::ScriptReloadStateValidator(ScriptMod &mod,
                                                       ScriptModReloadCandidate::State &state,
                                                       const ScriptModReloadOptions &options)
    : m_Mod(mod), m_State(state), m_Options(options) {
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

bool ScriptReloadStateValidator::ValidateDeclarations(ScriptReloadStateValidation &validation,
                                                      Failure &failure) {
    ScriptDiagnostic stateDiagnostic;
    if (!ScriptStateMigration::HasSaveHook(m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr,
                                           m_Mod.m_Runtime,
                                           validation.CurrentSavesState,
                                           stateDiagnostic)) {
        return FailWithDiagnostic(
            stateDiagnostic,
            BuildStateMigrationFailureFields("SaveState", "lookup_current_save", false, false, true),
            failure);
    }
    if (!validation.CurrentSavesState)
        return true;

    bool oldCanRestore = false;
    if (!ScriptStateMigration::HasRestoreState(m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr,
                                               m_Mod.m_Runtime,
                                               oldCanRestore,
                                               stateDiagnostic)) {
        return FailWithDiagnostic(
            stateDiagnostic,
            BuildStateMigrationFailureFields("RestoreState", "lookup_current_restore", false, false, true),
            failure);
    }
    if (!oldCanRestore) {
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

    bool candidateCanRestore = false;
    if (!ScriptStateMigration::HasRestoreHookOnType(
            m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr,
            m_State.CandidateRuntime,
            m_State.CandidateDefinition.ClassNamespace,
            m_State.CandidateDefinition.ClassName,
            candidateCanRestore,
            stateDiagnostic)) {
        return FailWithDiagnostic(
            stateDiagnostic,
            BuildStateMigrationFailureFields("RestoreState|MigrateState", "lookup_candidate_restore", false, false, true),
            failure,
            true);
    }
    if (!candidateCanRestore) {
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

    return true;
}

bool ScriptReloadStateValidator::ExecuteDryRunHooks(ScriptReloadStateValidation &validation,
                                                    Failure &failure) {
    if (!m_Options.DryRun || !m_Options.CheckStateHooks || !validation.CurrentSavesState)
        return true;

    ScriptStateBagHandle dryRunState(new (std::nothrow) ScriptStateBag());
    if (!dryRunState) {
        const ScriptDiagnostic diagnostic = MakeScriptDiagnostic(ScriptDiagnosticPhase::Runtime,
                                                                 "Reload dry-run could not allocate a StateBag.");
        return FailWithMessage(
            diagnostic,
            {{"boundary", "state_migration"},
             {"action", "retry_or_restart"}},
            failure);
    }
    dryRunState->SetScriptAccessEnabled(false);
    dryRunState->SetReloadState(true);

    const DryRunRegistrationSnapshot beforeRegistrations = CaptureRegistrations(m_Mod);

    ScriptDiagnostic stateDiagnostic;
    bool stateSaved = false;
    {
        ScriptModReloadPhaseScope statePhase(m_Mod, ScriptModReloadPhase::SaveState);
        if (!ScriptStateMigration::Save(m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr,
                                        m_Mod.m_Runtime,
                                        *dryRunState.Get(),
                                        stateSaved,
                                        stateDiagnostic)) {
            return FailWithDiagnostic(
                stateDiagnostic,
                BuildStateMigrationFailureFields("SaveState", "execute_current_save", true, true, true),
                failure);
        }
    }

    if (!stateSaved)
        return true;

    struct FrozenDryRunScopeGuard {
        ScriptMod &Mod;
        std::shared_ptr<ScriptRuntimeScope> SavedScope;
        BML_ModHandle SavedOwner = 0;
        bool SavedAccepting = false;

        explicit FrozenDryRunScopeGuard(ScriptMod &mod)
            : Mod(mod),
              SavedScope(mod.m_AuthorRuntime),
              SavedOwner(mod.m_ContextView.RuntimeOwner()) {
            if (SavedScope) {
                SavedAccepting = SavedScope->Accepting;
                SavedScope->Accepting = false;
            }
            auto frozen = std::make_shared<ScriptRuntimeScope>();
            frozen->Owner = SavedOwner;
            frozen->Context = 0;
            frozen->Active = false;
            frozen->Accepting = false;
            Mod.m_AuthorRuntime = frozen;
            Mod.m_ContextView.BindRuntime(frozen, 0);
        }

        ~FrozenDryRunScopeGuard() {
            if (SavedScope)
                SavedScope->Accepting = SavedAccepting;
            Mod.m_AuthorRuntime = SavedScope;
            Mod.m_ContextView.BindRuntime(SavedScope, SavedOwner);
        }

        FrozenDryRunScopeGuard(const FrozenDryRunScopeGuard &) = delete;
        FrozenDryRunScopeGuard &operator=(const FrozenDryRunScopeGuard &) = delete;
    } frozenScope(m_Mod);

    CKContext *ckContext = m_Mod.m_Context ? m_Mod.m_Context->GetCKContext() : nullptr;
    if (!m_State.CandidateRuntime.CreateObject(ckContext,
                                               m_State.CandidateDefinition.ClassNamespace,
                                               m_State.CandidateDefinition.ClassName,
                                               stateDiagnostic)) {
        return FailWithDiagnostic(
            stateDiagnostic,
            BuildStateMigrationFailureFields("CreateObject", "dry_run_create_candidate", false, true, true),
            failure,
            true);
    }

    bool migrated = false;
    {
        ScriptModReloadPhaseScope statePhase(m_Mod, ScriptModReloadPhase::MigrateState);
        if (!ScriptStateMigration::Migrate(ckContext,
                                           m_State.CandidateRuntime,
                                           m_Mod.m_Definition.Version,
                                           *dryRunState.Get(),
                                           migrated,
                                           stateDiagnostic)) {
            return FailWithDiagnostic(
                stateDiagnostic,
                BuildStateMigrationFailureFields("MigrateState", "execute_candidate_migrate", true, true, true),
                failure,
                true);
        }
    }

    bool restored = false;
    {
        ScriptModReloadPhaseScope statePhase(m_Mod, ScriptModReloadPhase::RestoreState);
        if (!ScriptStateMigration::Restore(ckContext,
                                           m_State.CandidateRuntime,
                                           *dryRunState.Get(),
                                           restored,
                                           stateDiagnostic)) {
            return FailWithDiagnostic(
                stateDiagnostic,
                BuildStateMigrationFailureFields("RestoreState", "execute_candidate_restore", true, true, true),
                failure,
                true);
        }
    }

    const DryRunRegistrationSnapshot afterRegistrations = CaptureRegistrations(m_Mod);
    if (!(beforeRegistrations == afterRegistrations)) {
        const ScriptDiagnostic diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime,
            "Reload dry-run state hooks mutated active mod registrations.");
        return FailWithMessage(
            diagnostic,
            {{"boundary", "state_migration"},
             {"action", "remove_side_effects_from_state_hooks"}},
            failure);
    }

    validation.DryRunStateHooksExecuted = true;
    validation.DryRunStateKeyCount = dryRunState->GetStoredCount();
    if (!migrated && !restored) {
        const ScriptDiagnostic diagnostic = MakeScriptDiagnostic(
            ScriptDiagnosticPhase::Runtime,
            "Reload dry-run saved state, but the candidate did not execute RestoreState(StateBag@) "
            "or MigrateState(fromVersion, StateBag@).");
        return FailWithMessage(
            diagnostic,
            {{"boundary", "state_migration"},
             {"required", "RestoreState(StateBag@) or MigrateState(fromVersion, StateBag@)"},
             {"action", "add_candidate_restore_hook"}},
            failure);
    }

    return true;
}

bool ScriptReloadStateValidator::Validate(ScriptReloadStateValidation &validation,
                                          Failure &failure) {
    validation = ScriptReloadStateValidation();
    failure = Failure();

    if (!m_Mod.m_State.IsLoaded())
        return true;
    if (!ValidateDeclarations(validation, failure))
        return false;
    return ExecuteDryRunHooks(validation, failure);
}

} // namespace BML
