#include "BML/Guids/Narratives.h"

#include <cstring>
#include <string>
#include <memory>

#include "BML/ILogger.h"
#include "CustomMaps/CustomMapLoad.h"
#include "Hooks/BehaviorFunctionPatch.h"
#include "Hooks/HookLifecycle.h"
#include "Loader/ModContext.h"
#include "Mods/BMLMod.h"

namespace {

BehaviorFunctionPatch g_ObjectLoadPatch;

} // namespace

HookLifecycle *HookLifecycle::s_ObjectLoadOwner = nullptr;

int HookLifecycle::ObjectLoad(const CKBehaviorContext &behcontext) {
    const CKBEHAVIORFCT original = g_ObjectLoadPatch.Original();
    if (!original)
        return CKBR_OK;

    ModContext *modContext = s_ObjectLoadOwner ? &s_ObjectLoadOwner->m_Context : nullptr;
    if (!modContext || behcontext.Context != modContext->GetCKContext())
        return original(behcontext);

    CKBehavior *beh = behcontext.Behavior;
    const bool wasLoading = beh->IsInputActive(0) != FALSE;

    CKBOOL dynamic = TRUE;
    CKBOOL addtoscene = TRUE;
    CKBOOL reuseMeshes = FALSE;
    CKBOOL reuseMaterials = FALSE;
    CK_CLASSID cid = CKCID_3DOBJECT;
    std::string fname;
    std::string mastername;

    if (wasLoading) {
        beh->GetLocalParameterValue(0, &dynamic);
        beh->GetInputParameterValue(2, &cid);
        beh->GetInputParameterValue(3, &addtoscene);
        beh->GetInputParameterValue(4, &reuseMeshes);
        beh->GetInputParameterValue(5, &reuseMaterials);

        if (const auto *value = static_cast<const char *>(beh->GetInputParameterReadDataPtr(0)))
            fname = value;
        if (const auto *value = static_cast<const char *>(beh->GetInputParameterReadDataPtr(1)))
            mastername = value;
    }

    CKBehavior *ownerScript = beh->GetOwnerScript();
    const bool isMap = ownerScript && ownerScript->GetName() &&
        std::strcmp(ownerScript->GetName(), "Levelinit_build") == 0;
    std::shared_ptr<CustomMapLoad::ObjectLoadProgress> customMap;
    if (wasLoading && isMap) {
        if (auto *builtin = modContext->GetModLoader().GetBuiltinMod())
            customMap = builtin->Maps().ClaimObjectLoad(*beh, fname);
    }
    const std::string &callbackName = customMap ? customMap->SourcePath() : fname;

    const int result = original(behcontext);

    if (!wasLoading)
        return result;

    XObjectArray *oarray = nullptr;
    if (void *outputArrayPtr = beh->GetOutputParameterWriteDataPtr(0))
        oarray = *static_cast<XObjectArray **>(outputArrayPtr);
    const bool loaded = oarray && beh->IsOutputActive(0) != FALSE &&
        beh->IsOutputActive(2) == FALSE;
    if (!loaded) {
        if (customMap)
            customMap->Complete(false);
        return result;
    }

    CKObject *masterobject = beh->GetOutputParameterObject(1);

    CKContext *ckContext = modContext->GetCKContext();
    modContext->BroadcastCallback(&IMod::OnLoadObject,
                                  callbackName.c_str(), isMap, mastername.c_str(), cid,
                                  addtoscene, reuseMeshes, reuseMaterials, dynamic, oarray,
                                  masterobject);

    for (CK_ID *id = oarray->Begin(); ckContext && id != oarray->End(); id++) {
        CKObject *obj = ckContext->GetObject(*id);
        if (obj && obj->GetClassID() == CKCID_BEHAVIOR) {
            auto *behavior = static_cast<CKBehavior *>(obj);
            if ((behavior->GetType() & CKBEHAVIORTYPE_SCRIPT) != 0) {
                modContext->BehaviorScriptLoaded(behavior);
                auto loadWindow = modContext->BehaviorInstallations().EnterLoadWindow(behavior);
                modContext->BroadcastCallback(&IMod::OnLoadScript, callbackName.c_str(), behavior);
            }
        }
    }

    if (customMap)
        customMap->Complete(true);

    return result;
}

bool HookLifecycle::AttachObjectLoad() {
    if (g_ObjectLoadPatch.IsInstalled())
        return s_ObjectLoadOwner == this;

    const BehaviorFunctionPatchResult result = g_ObjectLoadPatch.Install(
        VT_NARRATIVES_OBJECTLOAD, &HookLifecycle::ObjectLoad);
    if (!result) {
        if (ILogger *logger = m_Context.GetLogger())
            logger->Error("Object Load hook installation failed: %s",
                          BehaviorFunctionPatch::GetErrorName(result.Code));
        return false;
    }
    s_ObjectLoadOwner = this;
    return true;
}

bool HookLifecycle::DetachObjectLoad() {
    if (s_ObjectLoadOwner != this)
        return true;

    const BehaviorFunctionPatchResult result = g_ObjectLoadPatch.Remove();
    if (result.Code == BehaviorFunctionPatchError::OwnershipLost) {
        if (ILogger *logger = m_Context.GetLogger())
            logger->Warn("Object Load hook ownership changed; preserving the current function");
        s_ObjectLoadOwner = nullptr;
        return true;
    }
    if (!result)
        return false;

    s_ObjectLoadOwner = nullptr;
    return true;
}

bool HookLifecycle::OwnsObjectLoad() const {
    return s_ObjectLoadOwner == this && g_ObjectLoadPatch.IsInstalled();
}
