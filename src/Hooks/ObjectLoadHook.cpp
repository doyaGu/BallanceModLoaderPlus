#include "BML/Guids/Narratives.h"

#include <cstring>
#include <string>
#include <vector>

#include "Logging/Logger.h"
#include "CustomMaps/CustomMapLoad.h"
#include "Engine/Text.h"
#include "Hooks/BehaviorFunctionPatch.h"
#include "Hooks/HookLifecycle.h"
#include "Loader/ModContext.h"

namespace {

BehaviorFunctionPatch g_ObjectLoadPatch;

bool ReadSharedString(const BML_DataShare *share, const char *key,
                      std::string &value) {
    std::size_t size = 0;
    (void) BML_DataShare_CopyEx(share, key, nullptr, 0, &size);
    for (int retry = 0; retry != 3 && size != 0; ++retry) {
        std::vector<char> buffer(size, '\0');
        std::size_t fullSize = 0;
        const int copied = BML_DataShare_CopyEx(
            share, key, buffer.data(), buffer.size(), &fullSize);
        if (copied == 1 && fullSize == buffer.size() && buffer.back() == '\0') {
            value.assign(buffer.data(), buffer.size() - 1u);
            return true;
        }
        size = fullSize;
    }
    return false;
}

void PublishCustomMapResult(ModContext &context, BML_DataShare *share,
                            const CustomMapLoad::Request &request,
                            CustomMapLoad::Outcome outcome) {
    if (!CustomMapLoad::WriteResult(share, request.Attempt, outcome)) {
        if (Logger *logger = context.GetLogger())
            logger->Error("Failed to publish custom map Object Load result");
    }
    BML_DataShare_Remove(share, CustomMapLoad::RequestKey);
    BML_DataShare_Remove(share, CustomMapLoad::NameKey);
}

#if defined(_WIN32) && BML_RUNTIME_SDL
class ScopedObjectLoadPath {
public:
    explicit ScopedObjectLoadPath(const std::string &filename) : m_Filename(filename) {}
    ~ScopedObjectLoadPath() {
        if (m_Parameter)
            (void) m_Parameter->SetStringValue(m_Filename.c_str());
    }

    bool Encode(CKBehavior &behavior) {
        const auto native = BML::CKText::EncodeEnginePath(m_Filename);
        if (!native.Ok)
            return false;
        if (native.EncodedPath == m_Filename)
            return true;
        CKParameterIn *input = behavior.GetInputParameter(0);
        CKParameter *parameter = input ? input->GetRealSource() : nullptr;
        if (!parameter || parameter->SetStringValue(native.EncodedPath.c_str()) != CK_OK)
            return false;
        m_Parameter = parameter;
        return true;
    }

private:
    const std::string &m_Filename;
    CKParameter *m_Parameter = nullptr;
};
#endif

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
    std::string filename;
    std::string mastername;

    if (wasLoading) {
        beh->GetLocalParameterValue(0, &dynamic);
        beh->GetInputParameterValue(2, &cid);
        beh->GetInputParameterValue(3, &addtoscene);
        beh->GetInputParameterValue(4, &reuseMeshes);
        beh->GetInputParameterValue(5, &reuseMaterials);

        if (const auto *value = static_cast<const char *>(beh->GetInputParameterReadDataPtr(0)))
            filename = value;
        if (const auto *value = static_cast<const char *>(beh->GetInputParameterReadDataPtr(1))) {
            std::string storage;
            mastername = std::string(BML::CKText::Utf8Text(value, storage));
        }
    }

    CKBehavior *ownerScript = beh->GetOwnerScript();
    const bool isMap = ownerScript && ownerScript->GetName() &&
        std::strcmp(ownerScript->GetName(), "Levelinit_build") == 0;
    BML_DataShare *dataShare = modContext ? modContext->GetDataShare(nullptr) : nullptr;
    CustomMapLoad::Request request;
    const bool customMap = wasLoading && isMap && dataShare &&
        CustomMapLoad::ReadRequest(dataShare, request);
    std::string callbackName = BML::CKText::DecodeEnginePath(filename);
    if (wasLoading && isMap && dataShare)
        (void) ReadSharedString(dataShare, CustomMapLoad::NameKey, callbackName);

    int result;
    {
#if defined(_WIN32) && BML_RUNTIME_SDL
        // Behavior stores UTF-8 text on SDL, but the Windows CK file APIs use ACP.
        ScopedObjectLoadPath nativePath(filename);
        if (customMap && !nativePath.Encode(*beh)) {
            PublishCustomMapResult(*modContext, dataShare, request, CustomMapLoad::Outcome::Failed);
            return CKBR_PARAMETERERROR;
        }
#endif
        result = original(behcontext);
    }

    if (!wasLoading)
        return result;

    XObjectArray *oarray = nullptr;
    if (void *outputArrayPtr = beh->GetOutputParameterWriteDataPtr(0))
        oarray = *static_cast<XObjectArray **>(outputArrayPtr);
    const bool loaded = oarray && beh->IsOutputActive(0) != FALSE &&
        beh->IsOutputActive(2) == FALSE;
    if (!loaded) {
        if (customMap) {
            PublishCustomMapResult(
                *modContext, dataShare, request, CustomMapLoad::Outcome::Failed);
        }
        return result;
    }

    CKObject *masterobject = beh->GetOutputParameterObject(1);

    CKContext *ckContext = modContext->GetCKContext();
    modContext->DispatchLoadObject(
        callbackName.c_str(), isMap, mastername.c_str(), cid, addtoscene, reuseMeshes,
        reuseMaterials, dynamic, oarray, masterobject);

    for (CK_ID *id = oarray->Begin(); ckContext && id != oarray->End(); id++) {
        CKObject *obj = ckContext->GetObject(*id);
        if (obj && obj->GetClassID() == CKCID_BEHAVIOR) {
            auto *behavior = static_cast<CKBehavior *>(obj);
            if ((behavior->GetType() & CKBEHAVIORTYPE_SCRIPT) != 0) {
                modContext->DispatchLoadScript(callbackName.c_str(), behavior);
            }
        }
    }

    if (customMap) {
        PublishCustomMapResult(
            *modContext, dataShare, request, CustomMapLoad::Outcome::Loaded);
    } else if (isMap && dataShare) {
        BML_DataShare_Remove(dataShare, CustomMapLoad::NameKey);
    }

    return result;
}

bool HookLifecycle::AttachObjectLoad() {
    if (g_ObjectLoadPatch.IsInstalled())
        return s_ObjectLoadOwner == this;

    const BehaviorFunctionPatchResult result = g_ObjectLoadPatch.Install(
        VT_NARRATIVES_OBJECTLOAD, &HookLifecycle::ObjectLoad);
    if (!result) {
        if (Logger *logger = m_Context.GetLogger())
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
        if (Logger *logger = m_Context.GetLogger())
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
