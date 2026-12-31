#include "ScriptModContextView.h"

#include <angelscript.h>

#include "BML/IMod.h"
#include "BML/ILogger.h"
#include "Loader/ModContext.h"
#include "ScriptFacadeAccess.h"
#include "ScriptFunctionSupport.h"
#include "ScriptMod.h"
#include "ScriptModRuntime.h"

namespace BML {

ScriptMod *ScriptModContextView::AuthorizedOwner() const {
    auto *caller = ScriptModRuntime::GetCurrentScriptMod();
    return caller && MatchesCurrentOwner(caller, caller->Behaviors().Handle()) ? caller : nullptr;
}

std::string ScriptModContextView::GetModId() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetID() : "";
}

std::string ScriptModContextView::GetModName() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetName() : "";
}

void ScriptModContextView::LogInfo(const std::string &message) const {
    if (auto *owner = AuthorizedOwner())
        owner->LogInfo(message);
}

void ScriptModContextView::LogWarn(const std::string &message) const {
    if (auto *owner = AuthorizedOwner())
        owner->LogWarn(message);
}

void ScriptModContextView::LogError(const std::string &message) const {
    if (auto *owner = AuthorizedOwner())
        owner->LogError(message);
}

bool ScriptModContextView::IsReloading() const {
    auto *owner = AuthorizedOwner();
    return owner && owner->GetReloadPhase() != ScriptModReloadPhase::None;
}

ScriptModReloadPhase ScriptModContextView::GetReloadPhase() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetReloadPhase() : ScriptModReloadPhase::None;
}

unsigned int ScriptModContextView::GetReloadAttemptId() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetReloadAttemptId() : 0;
}

unsigned int ScriptModContextView::GetModGeneration() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetModGeneration() : 0;
}

unsigned int ScriptModContextView::GetRuntimeGeneration() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetRuntimeGeneration() : 0;
}

CKContext *ScriptModContextView::GetCKContext() const {
    return m_Context ? m_Context->GetCKContext() : nullptr;
}

CKRenderContext *ScriptModContextView::GetRenderContext() const {
    return m_Context ? m_Context->GetRenderContext() : nullptr;
}

CKAttributeManager *ScriptModContextView::GetAttributeManager() const {
    return m_Context ? m_Context->GetAttributeManager() : nullptr;
}

CKBehaviorManager *ScriptModContextView::GetBehaviorManager() const {
    return m_Context ? m_Context->GetBehaviorManager() : nullptr;
}

CKCollisionManager *ScriptModContextView::GetCollisionManager() const {
    return m_Context ? m_Context->GetCollisionManager() : nullptr;
}

InputHook *ScriptModContextView::GetInputManager() const {
    return m_Context ? m_Context->GetInputManager() : nullptr;
}

CKMessageManager *ScriptModContextView::GetMessageManager() const {
    return m_Context ? m_Context->GetMessageManager() : nullptr;
}

CKPathManager *ScriptModContextView::GetPathManager() const {
    return m_Context ? m_Context->GetPathManager() : nullptr;
}

CKParameterManager *ScriptModContextView::GetParameterManager() const {
    return m_Context ? m_Context->GetParameterManager() : nullptr;
}

CKRenderManager *ScriptModContextView::GetRenderManager() const {
    return m_Context ? m_Context->GetRenderManager() : nullptr;
}

CKSoundManager *ScriptModContextView::GetSoundManager() const {
    return m_Context ? m_Context->GetSoundManager() : nullptr;
}

CKTimeManager *ScriptModContextView::GetTimeManager() const {
    return m_Context ? m_Context->GetTimeManager() : nullptr;
}

bool ScriptModContextView::IsInGame() const {
    return m_Context && m_Context->IsIngame();
}

bool ScriptModContextView::IsInLevel() const {
    return m_Context && m_Context->IsInLevel();
}

bool ScriptModContextView::IsPaused() const {
    return m_Context && m_Context->IsPaused();
}

bool ScriptModContextView::IsPlaying() const {
    return m_Context && m_Context->IsPlaying();
}

bool ScriptModContextView::IsCheatEnabled() const {
    return m_Context && m_Context->IsCheatEnabled();
}

void ScriptModContextView::EnableCheat(bool enable) const {
    if (m_Context)
        m_Context->EnableCheat(enable);
}

void ScriptModContextView::ExitGame() const {
    if (m_Context)
        m_Context->ExitGame();
}

float ScriptModContextView::GetSRScore() const {
    return m_Context ? m_Context->GetSRScore() : 0.0f;
}

int ScriptModContextView::GetHSScore() const {
    return m_Context ? m_Context->GetHSScore() : 0;
}

std::string ScriptModContextView::GetDirectoryUtf8(int type) const {
    if (!m_Context)
        return "";
    const char *directory = m_Context->GetDirectoryUtf8(static_cast<DirectoryType>(type));
    return directory ? directory : "";
}

float ScriptModContextView::GetTimeMs() const {
    return ScriptFacadeAccess::GetTimeMs(GetTimeManager());
}

float ScriptModContextView::GetAbsoluteTimeMs() const {
    return ScriptFacadeAccess::GetAbsoluteTimeMs(GetTimeManager());
}

float ScriptModContextView::GetDeltaTimeMs() const {
    return ScriptFacadeAccess::GetDeltaTimeMs(GetTimeManager());
}

unsigned int ScriptModContextView::GetFrameCount() const {
    return ScriptFacadeAccess::GetFrameCount(GetTimeManager());
}

CKDataArray *ScriptModContextView::GetArrayByName(const std::string &name) const {
    return m_Context ? m_Context->GetArrayByName(name.c_str()) : nullptr;
}

CKGroup *ScriptModContextView::GetGroupByName(const std::string &name) const {
    return m_Context ? m_Context->GetGroupByName(name.c_str()) : nullptr;
}

CKMaterial *ScriptModContextView::GetMaterialByName(const std::string &name) const {
    return m_Context ? m_Context->GetMaterialByName(name.c_str()) : nullptr;
}

CKMesh *ScriptModContextView::GetMeshByName(const std::string &name) const {
    return m_Context ? m_Context->GetMeshByName(name.c_str()) : nullptr;
}

CK2dEntity *ScriptModContextView::Get2dEntityByName(const std::string &name) const {
    return m_Context ? m_Context->Get2dEntityByName(name.c_str()) : nullptr;
}

CK3dEntity *ScriptModContextView::Get3dEntityByName(const std::string &name) const {
    return m_Context ? m_Context->Get3dEntityByName(name.c_str()) : nullptr;
}

CK3dObject *ScriptModContextView::Get3dObjectByName(const std::string &name) const {
    return m_Context ? m_Context->Get3dObjectByName(name.c_str()) : nullptr;
}

CKCamera *ScriptModContextView::GetCameraByName(const std::string &name) const {
    return m_Context ? m_Context->GetCameraByName(name.c_str()) : nullptr;
}

CKTargetCamera *ScriptModContextView::GetTargetCameraByName(const std::string &name) const {
    return m_Context ? m_Context->GetTargetCameraByName(name.c_str()) : nullptr;
}

CKLight *ScriptModContextView::GetLightByName(const std::string &name) const {
    return m_Context ? m_Context->GetLightByName(name.c_str()) : nullptr;
}

CKTargetLight *ScriptModContextView::GetTargetLightByName(const std::string &name) const {
    return m_Context ? m_Context->GetTargetLightByName(name.c_str()) : nullptr;
}

CKSound *ScriptModContextView::GetSoundByName(const std::string &name) const {
    return m_Context ? m_Context->GetSoundByName(name.c_str()) : nullptr;
}

CKTexture *ScriptModContextView::GetTextureByName(const std::string &name) const {
    return m_Context ? m_Context->GetTextureByName(name.c_str()) : nullptr;
}

CKBehavior *ScriptModContextView::GetScriptByName(const std::string &name) const {
    return m_Context ? m_Context->GetScriptByName(name.c_str()) : nullptr;
}

ScriptTimerRef *ScriptModContextView::AddTimer(asIScriptObject *timer) const {
    if (auto *owner = AuthorizedOwner())
        return owner->AddScriptTimer(timer);
    return nullptr;
}

ScriptTimerRef *ScriptModContextView::SetTimeoutTicks(unsigned int delayTicks,
                                                      asIScriptFunction *callback,
                                                      const std::string &name) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->AddScriptTimeoutTicks(delayTicks, callback, name) : nullptr;
}

ScriptTimerRef *ScriptModContextView::SetTimeout(float delayMs,
                                                 asIScriptFunction *callback,
                                                 const std::string &name) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->AddScriptTimeoutMs(delayMs, callback, name) : nullptr;
}

ScriptTimerRef *ScriptModContextView::SetIntervalTicks(unsigned int delayTicks,
                                                       asIScriptFunction *callback,
                                                       const std::string &name) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->AddScriptIntervalTicks(delayTicks, callback, name) : nullptr;
}

ScriptTimerRef *ScriptModContextView::SetInterval(float delayMs,
                                                  asIScriptFunction *callback,
                                                  const std::string &name) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->AddScriptIntervalMs(delayMs, callback, name) : nullptr;
}

ScriptCommandRef *ScriptModContextView::RegisterCommand(asIScriptObject *command) const {
    if (auto *owner = AuthorizedOwner())
        return owner->RegisterScriptCommand(command);
    return nullptr;
}

ScriptCommandRef *ScriptModContextView::RegisterCommand(const ScriptCommandDefinition &definition,
                                                        asIScriptFunction *execute,
                                                        asIScriptFunction *complete) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->RegisterScriptCommand(definition, execute, complete) : nullptr;
}

bool ScriptModContextView::UnregisterCommand(const std::string &name) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->UnregisterScriptCommand(name);
}

ScriptMenuPageRef *ScriptModContextView::RegisterMenuPage(
    const ScriptMenuPageDefinition &definition,
    asIScriptFunction *draw, asIScriptFunction *enter,
    asIScriptFunction *leave) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->RegisterScriptMenuPage(
        definition, draw, enter, leave) : nullptr;
}

bool ScriptModContextView::UnregisterMenuPage(const std::string &id) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->UnregisterScriptMenuPage(id);
}

ScriptDataShareRequestRef *ScriptModContextView::RequestDataShare(asIScriptObject *request) const {
    if (auto *owner = AuthorizedOwner())
        return owner->RequestScriptDataShare(request);
    return nullptr;
}

ScriptDataShareRequestRef *ScriptModContextView::RequestDataShare(const std::string &key,
                                                                  int type,
                                                                  asIScriptFunction *callback,
                                                                  const std::string &name) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->RequestScriptDataShare(key, type, callback, name) : nullptr;
}

bool ScriptModContextView::CanUseImc() const {
    auto *caller = ScriptModRuntime::GetCurrentScriptMod();
    return caller && MatchesBehaviorOwner(caller, caller->Behaviors().Handle());
}

int ScriptModContextView::IsImcRpcAvailable(const std::string &route,
                                            bool &available) const {
    available = false;
    return CanUseImc()
               ? m_Owner->IsScriptImcRpcAvailable(route, available)
               : BML_ERROR_INVALID_HANDLE;
}

ScriptImcRequestRef *ScriptModContextView::CallImc(
    const std::string &route, const std::string &requestPayload,
    const std::string &responsePayload, const ScriptImcRecord &request,
    asIScriptFunction *callback, unsigned int timeoutMs) const {
    return CanUseImc()
               ? m_Owner->CallScriptImc(route, requestPayload, responsePayload,
                                        request, callback, timeoutMs)
               : nullptr;
}

ScriptImcSubscriptionRef *ScriptModContextView::SubscribeImc(
    const std::string &topic, const std::string &payload,
    asIScriptFunction *callback, unsigned int capacity) const {
    return CanUseImc()
               ? m_Owner->SubscribeScriptImc(topic, payload, callback, capacity)
               : nullptr;
}

int ScriptModContextView::PublishImc(const std::string &topic,
                                     const std::string &payload,
                                     const ScriptImcRecord &message,
                                     std::uint64_t &delivered) const {
    if (!CanUseImc()) {
        delivered = 0;
        return BML_ERROR_INVALID_HANDLE;
    }
    return m_Owner->PublishScriptImc(topic, payload, message, delivered);
}

int ScriptModContextView::GetImcSubscriberCount(
    const std::string &topic, std::uint64_t &count) const {
    if (!CanUseImc()) {
        count = 0;
        return BML_ERROR_INVALID_HANDLE;
    }
    return m_Owner->GetScriptImcSubscriberCount(topic, count);
}

ScriptImcProviderRef *ScriptModContextView::OpenImcProvider() const {
    return CanUseImc() ? m_Owner->OpenScriptImcProvider() : nullptr;
}

ScriptHookBlockRef *ScriptModContextView::CreateHookBlock(CKBehavior *ownerScript,
                                                          asIScriptFunction *callback,
                                                          const std::string &name,
                                                          int inputCount,
                                                          int outputCount) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->CreateScriptHookBlock(ownerScript, callback, name, inputCount, outputCount) : nullptr;
}

ScriptHookBlockRef *ScriptModContextView::InsertHookBlockAfter(CKBehavior *ownerScript,
                                                               CKBehavior *source,
                                                               asIScriptFunction *callback,
                                                               const std::string &name,
                                                               int sourceOutput,
                                                               int targetInput) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->InsertScriptHookBlockAfter(ownerScript, source, callback, name, sourceOutput, targetInput) : nullptr;
}

ScriptHookBlockRef *ScriptModContextView::InsertHookBlockBefore(CKBehavior *ownerScript,
                                                                CKBehavior *target,
                                                                asIScriptFunction *callback,
                                                                const std::string &name,
                                                                int sourceOutput,
                                                                int targetInput) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->InsertScriptHookBlockBefore(ownerScript, target, callback, name, sourceOutput, targetInput) : nullptr;
}

ScriptHookBlockRef *ScriptModContextView::InsertHookBlockBetween(CKBehavior *ownerScript,
                                                                 CKBehavior *source,
                                                                 CKBehavior *target,
                                                                 asIScriptFunction *callback,
                                                                 const std::string &name,
                                                                 int sourceOutput,
                                                                 int targetInput) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->InsertScriptHookBlockBetween(ownerScript, source, target, callback, name, sourceOutput, targetInput) : nullptr;
}

bool ScriptModContextView::RegisterBallType(const std::string &ballFile,
                                            const std::string &ballId,
                                            const std::string &ballName,
                                            const std::string &objName,
                                            float friction,
                                            float elasticity,
                                            float mass,
                                            const std::string &collGroup,
                                            float linearDamp,
                                            float rotDamp,
                                            float force,
                                            float radius) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->RegisterScriptBallType(ballFile, ballId, ballName, objName, friction, elasticity, mass,
                                                  collGroup, linearDamp, rotDamp, force, radius);
}

bool ScriptModContextView::RegisterFloorType(const std::string &floorName,
                                             float friction,
                                             float elasticity,
                                             float mass,
                                             const std::string &collGroup,
                                             bool enableColl) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->RegisterScriptFloorType(floorName, friction, elasticity, mass, collGroup, enableColl);
}

bool ScriptModContextView::RegisterModulBall(const std::string &modulName,
                                             bool fixed,
                                             float friction,
                                             float elasticity,
                                             float mass,
                                             const std::string &collGroup,
                                             bool frozen,
                                             bool enableColl,
                                             bool calcMassCenter,
                                             float linearDamp,
                                             float rotDamp,
                                             float radius) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->RegisterScriptModulBall(modulName, fixed, friction, elasticity, mass, collGroup,
                                                   frozen, enableColl, calcMassCenter, linearDamp, rotDamp, radius);
}

bool ScriptModContextView::RegisterModulConvex(const std::string &modulName,
                                               bool fixed,
                                               float friction,
                                               float elasticity,
                                               float mass,
                                               const std::string &collGroup,
                                               bool frozen,
                                               bool enableColl,
                                               bool calcMassCenter,
                                               float linearDamp,
                                               float rotDamp) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->RegisterScriptModulConvex(modulName, fixed, friction, elasticity, mass, collGroup,
                                                     frozen, enableColl, calcMassCenter, linearDamp, rotDamp);
}

bool ScriptModContextView::RegisterTrafo(const std::string &modulName) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->RegisterScriptTrafo(modulName);
}

bool ScriptModContextView::RegisterModul(const std::string &modulName) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->RegisterScriptModul(modulName);
}

std::string ScriptModContextView::GetModRootUtf8() const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->GetRootDirectoryUtf8() : "";
}

std::string ScriptModContextView::ResolveModPathUtf8(const std::string &relativePath) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->ResolveResourcePathUtf8(relativePath) : "";
}

bool ScriptModContextView::ModFileExistsUtf8(const std::string &relativePath) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->ModFileExistsUtf8(relativePath);
}

bool ScriptModContextView::ModDirectoryExistsUtf8(const std::string &relativePath) const {
    auto *owner = AuthorizedOwner();
    return owner && owner->ModDirectoryExistsUtf8(relativePath);
}

std::string ScriptModContextView::ReadModTextFileUtf8(const std::string &relativePath,
                                                      const std::string &defaultValue) const {
    auto *owner = AuthorizedOwner();
    return owner ? owner->ReadModTextFileUtf8(relativePath, defaultValue) : defaultValue;
}

int ScriptModContextView::GetCommandCount() const {
    return m_Context ? m_Context->GetCommandCount() : 0;
}

std::string ScriptModContextView::GetCommandName(int index) const {
    CommandContext::CommandInfo info;
    return m_Context && m_Context->GetCommandInfo(index, info) ? info.Name : "";
}

std::string ScriptModContextView::GetCommandAlias(int index) const {
    CommandContext::CommandInfo info;
    return m_Context && m_Context->GetCommandInfo(index, info) ? info.Alias : "";
}

std::string ScriptModContextView::GetCommandDescription(int index) const {
    CommandContext::CommandInfo info;
    return m_Context && m_Context->GetCommandInfo(index, info) ? info.Description : "";
}

bool ScriptModContextView::HasCommand(const std::string &name) const {
    CommandContext::CommandInfo info;
    return m_Context && m_Context->FindCommandInfo(name.c_str(), info);
}

bool ScriptModContextView::IsCommandCheat(const std::string &name) const {
    CommandContext::CommandInfo info;
    return m_Context && m_Context->FindCommandInfo(name.c_str(), info) && info.Cheat;
}

int ScriptModContextView::GetGlobalModCount() const {
    return m_Context ? m_Context->GetModCount() : 0;
}

std::string ScriptModContextView::GetGlobalModId(int index) const {
    IMod *mod = m_Context ? m_Context->GetMod(index) : nullptr;
    return mod ? mod->GetID() : "";
}

void ScriptModContextView::ExecuteCommand(const std::string &command) const {
    if (m_Context)
        m_Context->ExecuteCommand(command.c_str());
}

void ScriptModContextView::SkipRenderForNextTick() const {
    if (m_Context)
        m_Context->SkipRenderForNextTick();
}

} // namespace BML
