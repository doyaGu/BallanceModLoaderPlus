#include "AngelScript/AngelScriptImGuiBindings.h"
#include "AngelScript/CKAngelScriptAdapter.h"
#include "AngelScript/ScriptCallbackEvents.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModRuntime.h"
#include "Console/CommandContext.h"
#include "Loader/ModContext.h"

void ModContext::SendIngameMessage(const char *) {}

BMLImGuiASCallbackRecoveryScope::~BMLImGuiASCallbackRecoveryScope() = default;
bool BMLImGuiASCallbackRecoveryScope::Begin() { return false; }
void BMLImGuiASCallbackRecoveryScope::End(const char *, const char *) {}

BML::CommandRecord *ModContext::FindCommand(const char *) const {
    return nullptr;
}

bool ModContext::GetCommandInfo(int, BML::CommandContext::CommandInfo &) const {
    return false;
}

bool ModContext::FindCommandInfo(
    const char *, BML::CommandContext::CommandInfo &) const {
    return false;
}

bool ModContext::SetCommandEnabled(const void *, bool) {
    return true;
}

const char *CKAngelScriptAdapter::StatusName(CKAS_STATUS) {
    return "CKAS_TEST";
}

namespace BML {

bool CommandContext::RegisterCommand(const void *, std::shared_ptr<CommandRecord>, bool) {
    return false;
}

void CommandContext::PublishCommands(const void *) {}

bool CommandContext::HasCommand(const char *) const {
    return false;
}

CommandRecord *CommandContext::FindCommandByImplementation(const void *) const {
    return nullptr;
}

bool CommandContext::IsValidCommandAlias(const char *alias) {
    return alias && alias[0] != '\0';
}

bool CommandContext::IsValidCommandAlias(std::string_view alias) {
    return !alias.empty() && alias.find('\0') == std::string_view::npos;
}

bool CommandContext::IsValidCommandName(const char *name) {
    return name && name[0] != '\0';
}

bool CommandContext::IsValidCommandName(std::string_view name) {
    return !name.empty() && name.find('\0') == std::string_view::npos;
}

std::string CommandContext::NormalizeCommandName(const char *name) {
    std::string normalized = name ? name : "";
    for (char &ch : normalized) {
        if (ch >= 'A' && ch <= 'Z')
            ch = static_cast<char>(ch - 'A' + 'a');
    }
    return normalized;
}

CommandContext::UnregisterResult CommandContext::UnregisterCommand(const void *, const char *) {
    return UnregisterResult::NotFound;
}

void CommandContext::UnregisterCommands(const void *) {}

ScriptCurrentModScope::ScriptCurrentModScope(ScriptMod *) {}

ScriptCurrentModScope::~ScriptCurrentModScope() = default;

const char *ScriptMod::GetID() {
    return "test.script";
}

void ScriptMod::SetLoadFailure(const ScriptDiagnostic &) {}

void ScriptMod::ReportCallbackFailure(const ScriptDiagnostic &) {}

void ScriptMod::RecordScriptDiagnostic(const ScriptDiagnostic &) {}

bool ScriptMod::EnterScriptCall() const {
    return true;
}

bool ScriptMod::CanDispatchScriptCallback() {
    return true;
}

bool ScriptMod::CanDispatchScriptServiceCallback() {
    return true;
}

void ScriptMod::LeaveScriptCall() const {}

} // namespace BML

// These lifecycle tests have no live Loader context. Access checks fail closed;
// live owner/thread and runtime retirement checks run in the Player probe.
ModContextLease::ModContextLease() = default;
ModContextLease::~ModContextLease() = default;
BML::ScriptRuntimeAccess::ScriptRuntimeAccess(const BML::ScriptControlTicket &ticket, bool) {
    m_Code = ticket.Terminal ? BML_ERROR_INVALID_HANDLE : BML_OK;
}
NativeMod *ModLoader::FindNativeMod(const ModRecord *) const { return nullptr; }
bool ModLoader::CanDispatchOwner(const ModRecord *) const { return false; }
bool ModLoader::AcceptsOwnerWork(const ModRecord *) const { return false; }
ModRecord *ModLoader::FindMod(const char *) const { return nullptr; }
BML_ObjectRef BML::ObjectRefs::Issue(CKObject *) noexcept { return {}; }
CKObject *BML::ObjectRefs::Resolve(BML_ObjectRef) const noexcept { return nullptr; }
BML_ConfigPropertyHandle BML::Api::ConfigApi::HandleFor(ModRecord &, Property *) const noexcept {
    return 0;
}
