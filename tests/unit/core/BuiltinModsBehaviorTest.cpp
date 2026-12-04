#include "BML/BML.h"
#include "BML/Behavior.hpp"
#include "BML/Engine.hpp"
#include "BML/Guids.h"
#include "BML/Mod.hpp"

#include "CKAll.h"

#include "Api/BehaviorApi.h"
#include "Behavior/Blocks/HookBlock.h"
#include "Config/Config.h"
#include "Loader/ModContext.h"
#include "Loader/ModLoader.h"
#include "Loader/ModManager.h"
#include "Loader/ModRecord.h"
#include "Loader/NativeMod.h"
#include "Platform/Module.h"
#include "UI/Overlay.h"

#include <gtest/gtest.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

extern "C" {
int BML_CDECL BML_GetModInterface_DynamicFov(uint16_t major, const BML_ModInterfaceV2 **out);
int BML_CDECL BML_GetModInterface_DualBallControl(uint16_t major, const BML_ModInterfaceV2 **out);
int BML_CDECL BML_GetModInterface_NewSpawn(uint16_t major, const BML_ModInterfaceV2 **out);
int BML_CDECL BML_GetModInterface_BallSticky(uint16_t major, const BML_ModInterfaceV2 **out);
int BML_CDECL BML_GetModInterface_DebugUtilities(uint16_t major, const BML_ModInterfaceV2 **out);
}

namespace {

std::atomic<std::uint64_t> g_TempCounter{1};

template <class Base>
class Headless3dEntity : public Base {
public:
    Headless3dEntity(CKContext *ctx, CK_CLASSID classId)
        : m_ClassId(classId),
          m_World(VxMatrix::Identity()),
          m_InverseWorld(VxMatrix::Identity()),
          m_Position(0.0f, 0.0f, 0.0f) {
        if (this->m_ID == 0 && ctx && ctx->m_ObjectManager) {
            this->m_Context = ctx;
            this->m_ID = ctx->m_ObjectManager->RegisterObject(this);
        }
    }

    CK_CLASSID GetClassID() override { return m_ClassId; }
    CKBOOL IsInRenderContext(CKRenderContext *) override { return FALSE; }
    CKBOOL IsRootObject() override { return FALSE; }
    CKBOOL IsToBeRendered() override { return FALSE; }
    void SetZOrder(int) override {}
    int GetZOrder() override { return 0; }
    CKBOOL IsToBeRenderedLast() override { return FALSE; }
    CKBOOL AddPreRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *, CKBOOL) override { return TRUE; }
    CKBOOL RemovePreRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *) override { return TRUE; }
    CKBOOL SetRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *) override { return TRUE; }
    CKBOOL RemoveRenderCallBack() override { return TRUE; }
    CKBOOL AddPostRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *, CKBOOL) override { return TRUE; }
    CKBOOL RemovePostRenderCallBack(CK_RENDEROBJECT_CALLBACK, void *) override { return TRUE; }
    void RemoveAllCallbacks() override {}

    int GetChildrenCount() const override { return 0; }
    CK3dEntity *GetChild(int) const override { return nullptr; }
    CKBOOL SetParent(CK3dEntity *, CKBOOL) override { return TRUE; }
    CK3dEntity *GetParent() const override { return nullptr; }
    CKBOOL AddChild(CK3dEntity *, CKBOOL) override { return TRUE; }
    CKBOOL AddChildren(const XObjectPointerArray &, CKBOOL) override { return TRUE; }
    CKBOOL RemoveChild(CK3dEntity *) override { return TRUE; }
    CKBOOL CheckIfSameKindOfHierarchy(CK3dEntity *, CKBOOL) const override { return FALSE; }
    CK3dEntity *HierarchyParser(CK3dEntity *) const override { return nullptr; }
    CKDWORD GetFlags() const override { return 0; }
    void SetFlags(CKDWORD) override {}
    void SetPickable(CKBOOL) override {}
    CKBOOL IsPickable() const override { return FALSE; }
    void SetRenderChannels(CKBOOL) override {}
    CKBOOL AreRenderChannelsVisible() const override { return FALSE; }
    CKBOOL IsInViewFrustrum(CKRenderContext *, CKDWORD) override { return FALSE; }
    CKBOOL IsInViewFrustrumHierarchic(CKRenderContext *) override { return FALSE; }
    void IgnoreAnimations(CKBOOL) override {}
    CKBOOL AreAnimationIgnored() const override { return FALSE; }
    CKBOOL IsAllInsideFrustrum() const override { return FALSE; }
    CKBOOL IsAllOutsideFrustrum() const override { return FALSE; }
    void SetRenderAsTransparent(CKBOOL) override {}
    CKDWORD GetMoveableFlags() const override { return 0; }
    void SetMoveableFlags(CKDWORD) override {}
    CKDWORD ModifyMoveableFlags(CKDWORD, CKDWORD) override { return 0; }
    CKMesh *GetCurrentMesh() const override { return nullptr; }
    CKMesh *SetCurrentMesh(CKMesh *, CKBOOL) override { return nullptr; }
    int GetMeshCount() const override { return 0; }
    CKMesh *GetMesh(int) const override { return nullptr; }
    CKERROR AddMesh(CKMesh *) override { return CK_OK; }
    CKERROR RemoveMesh(CKMesh *) override { return CK_OK; }
    void LookAt(const VxVector *, CK3dEntity *, CKBOOL) override {}
    void Rotate3f(float, float, float, float, CK3dEntity *, CKBOOL) override {}
    void Rotate(const VxVector *, float, CK3dEntity *, CKBOOL) override {}
    void Translate3f(float, float, float, CK3dEntity *, CKBOOL) override {}
    void Translate(const VxVector *, CK3dEntity *, CKBOOL) override {}
    void AddScale3f(float, float, float, CKBOOL, CKBOOL) override {}
    void AddScale(const VxVector *, CKBOOL, CKBOOL) override {}
    void SetPosition3f(float x, float y, float z, CK3dEntity * = nullptr, CKBOOL = FALSE) override {
        m_Position.Set(x, y, z);
    }
    void SetPosition(const VxVector *pos, CK3dEntity * = nullptr, CKBOOL = FALSE) override {
        if (pos)
            m_Position = *pos;
    }
    void GetPosition(VxVector *pos, CK3dEntity * = nullptr) const override {
        if (pos)
            *pos = m_Position;
    }
    void SetOrientation(const VxVector *, const VxVector *, const VxVector *, CK3dEntity *,
                        CKBOOL) override {}
    void GetOrientation(VxVector *, VxVector *, VxVector *, CK3dEntity *) override {}
    void SetQuaternion(const VxQuaternion *, CK3dEntity *, CKBOOL, CKBOOL) override {}
    void GetQuaternion(VxQuaternion *, CK3dEntity *) override {}
    void SetScale3f(float, float, float, CKBOOL, CKBOOL) override {}
    void SetScale(const VxVector *, CKBOOL, CKBOOL) override {}
    void GetScale(VxVector *, CKBOOL) override {}
    CKBOOL ConstructWorldMatrix(const VxVector *, const VxVector *, const VxQuaternion *) override {
        return TRUE;
    }
    CKBOOL ConstructWorldMatrixEx(const VxVector *, const VxVector *, const VxQuaternion *,
                                  const VxQuaternion *, float) override {
        return TRUE;
    }
    CKBOOL ConstructLocalMatrix(const VxVector *, const VxVector *, const VxQuaternion *) override {
        return TRUE;
    }
    CKBOOL ConstructLocalMatrixEx(const VxVector *, const VxVector *, const VxQuaternion *,
                                  const VxQuaternion *, float) override {
        return TRUE;
    }
    CKBOOL Render(CKRenderContext *, CKDWORD) override { return TRUE; }
    int RayIntersection(const VxVector *, const VxVector *, VxIntersectionDesc *, CK3dEntity *,
                        CK_RAYINTERSECTION) override {
        return 0;
    }
    void GetRenderExtents(VxRect &) const override {}
    const VxMatrix &GetLastFrameMatrix() const override { return m_World; }
    void SetLocalMatrix(const VxMatrix &mat, CKBOOL = FALSE) override { m_World = mat; }
    const VxMatrix &GetLocalMatrix() const override { return m_World; }
    void SetWorldMatrix(const VxMatrix &mat, CKBOOL = FALSE) override { m_World = mat; }
    const VxMatrix &GetWorldMatrix() const override { return m_World; }
    const VxMatrix &GetInverseWorldMatrix() const override { return m_InverseWorld; }
    void Transform(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void InverseTransform(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void TransformVector(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void InverseTransformVector(VxVector *, const VxVector *, CK3dEntity *) const override {}
    void TransformMany(VxVector *, const VxVector *, int, CK3dEntity *) const override {}
    void InverseTransformMany(VxVector *, const VxVector *, int, CK3dEntity *) const override {}
    void ChangeReferential(CK3dEntity *) override {}
    CKPlace *GetReferencePlace() const override { return nullptr; }
    void AddObjectAnimation(CKObjectAnimation *) override {}
    void RemoveObjectAnimation(CKObjectAnimation *) override {}
    CKObjectAnimation *GetObjectAnimation(int) const override { return nullptr; }
    int GetObjectAnimationCount() const override { return 0; }
    CKSkin *CreateSkin() override { return nullptr; }
    CKBOOL DestroySkin() override { return TRUE; }
    CKBOOL UpdateSkin() override { return TRUE; }
    CKSkin *GetSkin() const override { return nullptr; }
    void UpdateBox(CKBOOL) override {}
    const VxBbox &GetBoundingBox(CKBOOL) override { return m_Box; }
    CKBOOL SetBoundingBox(const VxBbox *, CKBOOL) override { return TRUE; }
    const VxBbox &GetHierarchicalBox(CKBOOL) override { return m_Box; }
    CKBOOL GetBaryCenter(VxVector *) override { return FALSE; }
    float GetRadius() override { return 0.0f; }

private:
    CK_CLASSID m_ClassId = CKCID_3DENTITY;
    VxMatrix m_World{};
    VxMatrix m_InverseWorld{};
    VxVector m_Position{};
    VxBbox m_Box{};
};

class Headless3dObject final : public Headless3dEntity<CK3dObject> {
public:
    using Headless3dEntity<CK3dObject>::Headless3dEntity;
};

class HeadlessTargetCamera final : public Headless3dEntity<CKTargetCamera> {
public:
    using Headless3dEntity<CKTargetCamera>::Headless3dEntity;

    float GetFrontPlane() override { return 1.0f; }
    void SetFrontPlane(float) override {}
    float GetBackPlane() override { return 4000.0f; }
    void SetBackPlane(float) override {}
    float GetFov() override { return m_Fov; }
    void SetFov(float fov) override { m_Fov = fov; }
    int GetProjectionType() override { return CK_PERSPECTIVEPROJECTION; }
    void SetProjectionType(int) override {}
    void SetOrthographicZoom(float) override {}
    float GetOrthographicZoom() override { return 1.0f; }
    void SetAspectRatio(int, int) override {}
    void GetAspectRatio(int &w, int &h) override {
        w = 4;
        h = 3;
    }
    void ComputeProjectionMatrix(VxMatrix &mat) override { mat = VxMatrix::Identity(); }
    void ResetRoll() override {}
    void Roll(float) override {}
    CK3dEntity *GetTarget() override { return m_Target; }
    void SetTarget(CK3dEntity *target) override { m_Target = target; }

private:
    float m_Fov = 1.0f;
    CK3dEntity *m_Target = nullptr;
};

class HeadlessRenderContext final : public CKRenderContext {
public:
    HeadlessRenderContext(CKContext *ctx, int width, int height)
        : CKRenderContext(ctx, const_cast<char *>("HeadlessRenderContext")),
          m_Width(width),
          m_Height(height),
          m_Identity(VxMatrix::Identity()) {}

    void AddObject(CKRenderObject *) override {}
    void AddObjectWithHierarchy(CKRenderObject *) override {}
    void RemoveObject(CKRenderObject *) override {}
    CKBOOL IsObjectAttached(CKRenderObject *) override { return FALSE; }
    const XObjectArray &Compute3dRootObjects() override { return m_EmptyObjects; }
    const XObjectArray &Compute2dRootObjects() override { return m_EmptyObjects; }
    CK2dEntity *Get2dRoot(CKBOOL) override { return nullptr; }
    void DetachAll() override {}
    void ForceCameraSettingsUpdate() override {}
    void PrepareCameras(CK_RENDER_FLAGS) override {}
    CKERROR Clear(CK_RENDER_FLAGS, CKDWORD) override { return CK_OK; }
    CKERROR DrawScene(CK_RENDER_FLAGS) override { return CK_OK; }
    CKERROR BackToFront(CK_RENDER_FLAGS) override { return CK_OK; }
    CKERROR Render(CK_RENDER_FLAGS) override { return CK_OK; }
    void AddPreRenderCallBack(CK_RENDERCALLBACK, void *, CKBOOL) override {}
    void RemovePreRenderCallBack(CK_RENDERCALLBACK, void *) override {}
    void AddPostRenderCallBack(CK_RENDERCALLBACK, void *, CKBOOL, CKBOOL) override {}
    void RemovePostRenderCallBack(CK_RENDERCALLBACK, void *) override {}
    void AddPostSpriteRenderCallBack(CK_RENDERCALLBACK, void *, CKBOOL) override {}
    void RemovePostSpriteRenderCallBack(CK_RENDERCALLBACK, void *) override {}
    VxDrawPrimitiveData *GetDrawPrimitiveStructure(CKRST_DPFLAGS, int) override { return nullptr; }
    CKWORD *GetDrawPrimitiveIndices(int) override { return nullptr; }
    void Transform(VxVector *, VxVector *, CK3dEntity *) override {}
    void TransformVertices(int, VxTransformData *, CK3dEntity *) override {}
    CKERROR GoFullScreen(int, int, int, int, int) override { return CK_OK; }
    CKERROR StopFullScreen() override { return CK_OK; }
    CKBOOL IsFullScreen() override { return FALSE; }
    int GetDriverIndex() override { return 0; }
    CKBOOL ChangeDriver(int) override { return FALSE; }
    WIN_HANDLE GetWindowHandle() override { return nullptr; }
    void ScreenToClient(Vx2DVector *) override {}
    void ClientToScreen(Vx2DVector *) override {}
    CKERROR SetWindowRect(VxRect &, CKDWORD) override { return CK_OK; }
    void GetWindowRect(VxRect &r, CKBOOL) override {
        r.SetCorners(0.0f, 0.0f, static_cast<float>(m_Width), static_cast<float>(m_Height));
    }
    int GetHeight() override { return m_Height; }
    int GetWidth() override { return m_Width; }
    CKERROR Resize(int, int, int, int, CKDWORD) override { return CK_OK; }
    void SetViewRect(VxRect &) override {}
    void GetViewRect(VxRect &r) override {
        r.SetCorners(0.0f, 0.0f, static_cast<float>(m_Width), static_cast<float>(m_Height));
    }
    VX_PIXELFORMAT GetPixelFormat(int *, int *, int *) override { return _32_ARGB8888; }
    void SetState(VXRENDERSTATETYPE, CKDWORD) override {}
    CKDWORD GetState(VXRENDERSTATETYPE) override { return 0; }
    CKBOOL SetTexture(CKTexture *, CKBOOL, int) override { return TRUE; }
#if BML_RUNTIME_SDL
    CKTexture *GetTexture(int) override { return nullptr; }
#endif
    CKBOOL SetTextureStageState(CKRST_TEXTURESTAGESTATETYPE, CKDWORD, int) override { return TRUE; }
    CKDWORD GetTextureStageState(CKRST_TEXTURESTAGESTATETYPE, int) override { return 0; }
    CKRasterizerContext *GetRasterizerContext() override { return nullptr; }
    void SetClearBackground(CKBOOL) override {}
    CKBOOL GetClearBackground() override { return FALSE; }
    void SetClearZBuffer(CKBOOL) override {}
    CKBOOL GetClearZBuffer() override { return FALSE; }
    void GetGlobalRenderMode(VxShadeType *, CKBOOL *, CKBOOL *) override {}
    void SetGlobalRenderMode(VxShadeType, CKBOOL, CKBOOL) override {}
    void SetCurrentRenderOptions(CKDWORD) override {}
    CKDWORD GetCurrentRenderOptions() override { return 0; }
    void ChangeCurrentRenderOptions(CKDWORD, CKDWORD) override {}
    void SetCurrentExtents(VxRect &) override {}
    void GetCurrentExtents(VxRect &) override {}
    void SetAmbientLight(float, float, float) override {}
    void SetAmbientLight(CKDWORD) override {}
    CKDWORD GetAmbientLight() override { return 0; }
    void SetFogMode(VXFOG_MODE) override {}
    void SetFogStart(float) override {}
    void SetFogEnd(float) override {}
    void SetFogDensity(float) override {}
    void SetFogColor(CKDWORD) override {}
    VXFOG_MODE GetFogMode() override { return VXFOG_NONE; }
    float GetFogStart() override { return 0.0f; }
    float GetFogEnd() override { return 0.0f; }
    float GetFogDensity() override { return 0.0f; }
    CKDWORD GetFogColor() override { return 0; }
    CKBOOL DrawPrimitive(VXPRIMITIVETYPE, CKWORD *, int, VxDrawPrimitiveData *) override {
        return TRUE;
    }
    void SetWorldTransformationMatrix(const VxMatrix &) override {}
    void SetProjectionTransformationMatrix(const VxMatrix &) override {}
    void SetViewTransformationMatrix(const VxMatrix &) override {}
    const VxMatrix &GetWorldTransformationMatrix() override { return m_Identity; }
    const VxMatrix &GetProjectionTransformationMatrix() override { return m_Identity; }
    const VxMatrix &GetViewTransformationMatrix() override { return m_Identity; }
    CKBOOL SetUserClipPlane(CKDWORD, const VxPlane &) override { return FALSE; }
    CKBOOL GetUserClipPlane(CKDWORD, VxPlane &) override { return FALSE; }
    CKRenderObject *Pick(int, int, CKPICKRESULT *, CKBOOL) override { return nullptr; }
    CKRenderObject *Pick(CKPOINT, CKPICKRESULT *, CKBOOL) override { return nullptr; }
    CKERROR RectPick(const VxRect &, XObjectPointerArray &, CKBOOL) override { return CK_OK; }
    void AttachViewpointToCamera(CKCamera *) override {}
    void DetachViewpointFromCamera() override {}
    CKCamera *GetAttachedCamera() override { return nullptr; }
    CK3dEntity *GetViewpoint() override { return nullptr; }
    CKMaterial *GetBackgroundMaterial() override { return nullptr; }
    void GetBoundingBox(VxBbox *) override {}
    void GetStats(VxStats *) override {}
    void SetCurrentMaterial(CKMaterial *, CKBOOL) override {}
    void Activate(CKBOOL) override {}
    int DumpToMemory(const VxRect *, VXBUFFER_TYPE, VxImageDescEx &) override { return 0; }
    int CopyToVideo(const VxRect *, VXBUFFER_TYPE, VxImageDescEx &) override { return 0; }
    CKERROR DumpToFile(CKSTRING, const VxRect *, VXBUFFER_TYPE) override { return CK_OK; }
    VxDirectXData *GetDirectXInfo() override { return nullptr; }
    void WarnEnterThread() override {}
    void WarnExitThread() override {}
    CK2dEntity *Pick2D(const Vx2DVector &) override { return nullptr; }
    CKBOOL SetRenderTarget(CKTexture *, int) override { return FALSE; }
    void AddRemoveSequence(CKBOOL) override {}
    void SetTransparentMode(CKBOOL) override {}
    void AddDirtyRect(CKRECT *) override {}
    void RestoreScreenBackup() override {}
    CKDWORD GetStencilFreeMask() override { return 0; }
    void UsedStencilBits(CKDWORD) override {}
    int GetFirstFreeStencilBits() override { return 0; }
    VxDrawPrimitiveData *LockCurrentVB(CKDWORD) override { return nullptr; }
    CKBOOL ReleaseCurrentVB() override { return TRUE; }
    void SetTextureMatrix(const VxMatrix &, int) override {}
    const VxMatrix &GetTextureMatrix(int) override { return m_Identity; }
    void SetStereoParameters(float, float) override {}
    void GetStereoParameters(float &, float &) override {}
#if BML_RUNTIME_SDL
    CKBOOL SetRenderOptionsCallBack(CK_RENDEROPTIONSCALLBACK, void *) override { return TRUE; }
    CKBOOL RemoveRenderOptionsCallBack(CK_RENDEROPTIONSCALLBACK, void *) override { return TRUE; }
#endif

private:
    int m_Width = 1280;
    int m_Height = 720;
    VxMatrix m_Identity{};
    XObjectArray m_EmptyObjects;
};

class HeadlessRenderManager final : public CKRenderManager {
public:
    HeadlessRenderManager(CKContext *ctx, CKRenderContext *rc)
        : CKRenderManager(ctx, const_cast<char *>("HeadlessRenderManager")), m_RC(rc) {}

    int GetRenderDriverCount() override { return 0; }
    VxDriverDesc *GetRenderDriverDescription(int) override { return nullptr; }
    void GetDesiredTexturesVideoFormat(VxImageDescEx &) override {}
    void SetDesiredTexturesVideoFormat(VxImageDescEx &) override {}
    CKRenderContext *GetRenderContext(int pos) override { return pos == 0 ? m_RC : nullptr; }
    CKRenderContext *GetRenderContextFromPoint(CKPOINT &) override { return nullptr; }
    int GetRenderContextCount() override { return m_RC ? 1 : 0; }
    void Process() override {}
    void FlushTextures() override {}
    CKRenderContext *CreateRenderContext(void *, int, CKRECT *, CKBOOL, int, int, int,
                                         int) override {
        return nullptr;
    }
    CKERROR DestroyRenderContext(CKRenderContext *) override { return CK_OK; }
    void RemoveRenderContext(CKRenderContext *) override {}
    CKVertexBuffer *CreateVertexBuffer() override { return nullptr; }
    void DestroyVertexBuffer(CKVertexBuffer *) override {}
    void SetRenderOptions(CKSTRING, CKDWORD) override {}
    const VxEffectDescription &GetEffectDescription(int) override { return m_Effect; }
    int GetEffectCount() override { return 0; }
    int AddEffect(const VxEffectDescription &) override { return 0; }

private:
    CKRenderContext *m_RC = nullptr;
    VxEffectDescription m_Effect{};
};

CKObject *Create3dEntity(CKContext *ctx) { return new Headless3dObject(ctx, CKCID_3DENTITY); }
CKObject *Create3dObject(CKContext *ctx) { return new Headless3dObject(ctx, CKCID_3DOBJECT); }
CKObject *CreateCamera(CKContext *ctx) { return new HeadlessTargetCamera(ctx, CKCID_CAMERA); }
CKObject *CreateTargetCamera(CKContext *ctx) {
    return new HeadlessTargetCamera(ctx, CKCID_TARGETCAMERA);
}

CKSTRING RenderObjName() { return const_cast<CKSTRING>("RenderObject"); }
CKSTRING Entity3dName() { return const_cast<CKSTRING>("3DEntity"); }
CKSTRING Object3dName() { return const_cast<CKSTRING>("3DObject"); }
CKSTRING CameraName() { return const_cast<CKSTRING>("Camera"); }
CKSTRING TargetCameraName() { return const_cast<CKSTRING>("TargetCamera"); }

void RegisterHeadless3dClasses() {
    CKClassRegister(CKCID_RENDEROBJECT, CKCID_BEOBJECT, nullptr, nullptr, RenderObjName, nullptr,
                    nullptr);
    CKClassRegister(CKCID_3DENTITY, CKCID_RENDEROBJECT, nullptr, Create3dEntity, Entity3dName,
                    nullptr, nullptr);
    CKClassRegisterAssociatedParameter(CKCID_3DENTITY, CKPGUID_3DENTITY);
    CKClassRegister(CKCID_3DOBJECT, CKCID_3DENTITY, nullptr, Create3dObject, Object3dName, nullptr,
                    nullptr);
    CKClassRegisterAssociatedParameter(CKCID_3DOBJECT, CKPGUID_3DENTITY);
    CKClassRegister(CKCID_CAMERA, CKCID_3DENTITY, nullptr, CreateCamera, CameraName, nullptr,
                    nullptr);
    CKClassRegisterAssociatedParameter(CKCID_CAMERA, CKPGUID_3DENTITY);
    CKClassRegister(CKCID_TARGETCAMERA, CKCID_CAMERA, nullptr, CreateTargetCamera, TargetCameraName,
                    nullptr, nullptr);
    CKClassRegisterAssociatedParameter(CKCID_TARGETCAMERA, CKPGUID_3DENTITY);
    CKBuildClassHierarchyTable();
}

int NoOpBehaviorFn(const CKBehaviorContext &) { return CKBR_OK; }

int StubObjectLoadFn(const CKBehaviorContext &behContext) {
    CKBehavior *beh = behContext.Behavior;
    if (!beh)
        return CKBR_PARAMETERERROR;
    beh->ActivateInput(0, FALSE);
    auto *dummy = behContext.Context->CreateObject(CKCID_3DOBJECT, const_cast<char *>("StubLoaded"));
    if (CKParameterOut *p1 = beh->GetOutputParameter(1)) {
        CK_ID id = dummy ? dummy->GetID() : 0;
        p1->SetValue(&id, sizeof(id));
    }
    beh->ActivateOutput(0, TRUE);
    return CKBR_OK;
}

CKERROR CreateKeepActiveProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Keep Active");
    proto->DeclareInput("In");
    proto->DeclareInput("Stop");
    proto->DeclareOutput("Out");
    proto->DeclareOutput("Loop");
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreatePerSecondProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Per Second");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("A", CKPGUID_FLOAT);
    proto->DeclareOutParameter("B", CKPGUID_FLOAT);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreatePhysicsImpulseProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("SetPhysicsImpulse");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("Position", CKPGUID_VECTOR);
    proto->DeclareInParameter("PosRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Direction", CKPGUID_VECTOR);
    proto->DeclareInParameter("DirRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Impulse", CKPGUID_FLOAT);
    proto->SetApplyToClassID(CKCID_3DENTITY);
    proto->SetBehaviorFlags(CKBEHAVIOR_TARGETABLE);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreateKeyEventProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Key Event");
    proto->DeclareInput("On");
    proto->DeclareInput("Off");
    proto->DeclareOutput("Pressed");
    proto->DeclareOutput("Released");
    proto->DeclareInParameter("Key", CKPGUID_KEY);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreatePhysicsForceProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("SetPhysicsForce");
    proto->DeclareInput("On");
    proto->DeclareInput("Off");
    proto->DeclareOutput("Out 0");
    proto->DeclareOutput("Out 1");
    proto->DeclareInParameter("Position", CKPGUID_VECTOR);
    proto->DeclareInParameter("PosRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Direction", CKPGUID_VECTOR);
    proto->DeclareInParameter("DirRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Force", CKPGUID_FLOAT);
    proto->SetApplyToClassID(CKCID_3DENTITY);
    proto->SetBehaviorFlags(CKBEHAVIOR_TARGETABLE);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreateObjectLoadProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Object Load");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("File", CKPGUID_STRING);
    proto->DeclareInParameter("Master", CKPGUID_STRING);
    proto->DeclareInParameter("Class", CKPGUID_CLASSID);
    proto->DeclareInParameter("AddToScene", CKPGUID_BOOL);
    proto->DeclareInParameter("ReuseMeshes", CKPGUID_BOOL);
    proto->DeclareInParameter("ReuseMaterials", CKPGUID_BOOL);
    proto->DeclareSetting("Dynamic", CKPGUID_BOOL);
    proto->DeclareOutParameter("Objects", CKPGUID_OBJECTARRAY);
    proto->DeclareOutParameter("MasterObj", CKPGUID_OBJECT);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(StubObjectLoadFn);
    *pproto = proto;
    return CK_OK;
}

void RegisterHeadlessPrototypes(XObjectDeclarationArray *reg) {
    auto addDecl = [&](const char *name, CKGUID guid, CKDLL_CREATEPROTOFUNCTION fn,
                       CK_CLASSID cid = CKCID_BEOBJECT) {
        auto *decl = CreateCKObjectDeclaration(const_cast<char *>(name));
        decl->SetType(CKDLL_BEHAVIORPROTOTYPE);
        decl->SetGuid(guid);
        decl->SetVersion(0x00010000);
        decl->SetCreationFunction(fn);
        decl->SetCompatibleClassId(cid);
        CKStoreDeclaration(reg, decl);
    };
    addDecl("Keep Active", VT_LOGICS_KEEPACTIVE, CreateKeepActiveProto);
    addDecl("Per Second", VT_LOGICS_PERSECOND, CreatePerSecondProto);
    addDecl("SetPhysicsImpulse", PHYSICS_RT_PHYSICSIMPULSE, CreatePhysicsImpulseProto,
            CKCID_3DENTITY);
    addDecl("Key Event", VT_CONTROLLERS_KEYEVENT, CreateKeyEventProto);
    addDecl("SetPhysicsForce", PHYSICS_RT_PHYSICSFORCE, CreatePhysicsForceProto, CKCID_3DENTITY);
    addDecl("Object Load", VT_NARRATIVES_OBJECTLOAD, CreateObjectLoadProto);
    BML::Behavior::Internal::HookBlock::Register(reg);
}

class DeclarationLoader : public CKPluginManager {
public:
    using CKPluginManager::InitializeBehaviors;
};

class HeadlessCkEnvironment final : public ::testing::Environment {
public:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
        RegisterHeadless3dClasses();
        DeclarationLoader loader;
        CKPluginEntry entry;
        entry.m_IndexInCategory = -1;
        entry.m_BehaviorsInfo = new CKPluginEntryBehaviorsData;
        loader.InitializeBehaviors(RegisterHeadlessPrototypes, entry);
    }

    void TearDown() override { CKShutdown(); }
};

const ::testing::Environment *const g_Env =
    ::testing::AddGlobalTestEnvironment(new HeadlessCkEnvironment);

class TestModManager final : public ModManager {
public:
    explicit TestModManager(CKContext *ctx) : ModManager(ctx) {}
    ModContext *Context() const noexcept { return m_ModContext; }
};

class BuiltinModsHost {
public:
    void SetUp() {
        m_PreviousCwd = std::filesystem::current_path();
        const auto id = g_TempCounter.fetch_add(1, std::memory_order_relaxed);
        m_WorkDir = std::filesystem::temp_directory_path() /
                    ("bml_builtin_mods_" + std::to_string(id));
        std::filesystem::remove_all(m_WorkDir);
        std::filesystem::create_directories(m_WorkDir);
        std::filesystem::current_path(m_WorkDir);

        ASSERT_EQ(CK_OK, CKCreateContext(&m_CK, nullptr, 0,
                                         CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND));
        ASSERT_NE(m_CK, nullptr);

        // Register CKPGUID_KEY & CKPGUID_3DENTITY if omitted by headless CK2.
        if (CKParameterManager *pm = m_CK->GetParameterManager()) {
            if (!pm->GetParameterTypeDescription(CKPGUID_KEY)) {
                const CKParameterTypeDesc *intDesc = pm->GetParameterTypeDescription(CKPGUID_INT);
                ASSERT_NE(intDesc, nullptr);
                CKParameterTypeDesc keyDesc = *intDesc;
                keyDesc.Guid = CKPGUID_KEY;
                keyDesc.DerivedFrom = CKPGUID_INT;
                keyDesc.TypeName = const_cast<char *>("Key");
                pm->RegisterParameterType(&keyDesc);
            }
            if (CKParameterTypeDesc *existing3d =
                    pm->GetParameterTypeDescription(CKPGUID_3DENTITY)) {
                existing3d->Cid = CKCID_3DENTITY;
            } else {
                const CKParameterTypeDesc *objDesc =
                    pm->GetParameterTypeDescription(CKPGUID_BEOBJECT);
                ASSERT_NE(objDesc, nullptr);
                CKParameterTypeDesc eDesc = *objDesc;
                eDesc.Guid = CKPGUID_3DENTITY;
                eDesc.DerivedFrom = CKPGUID_BEOBJECT;
                eDesc.Cid = CKCID_3DENTITY;
                eDesc.TypeName = const_cast<char *>("3D Entity");
                pm->RegisterParameterType(&eDesc);
            }
            if (CKClassDesc *cd = CKGetClassDesc(CKCID_3DENTITY))
                cd->Parameter = CKPGUID_3DENTITY;
        }

        // Create a live Level & Scene so BallSticky's OnLoad can add Ball_Sticky_Ref to current scene.
        auto *level = CKLevel::Cast(m_CK->CreateObject(CKCID_LEVEL, const_cast<char *>("Level")));
        auto *scene = CKScene::Cast(m_CK->CreateObject(CKCID_SCENE, const_cast<char *>("Scene")));
        ASSERT_NE(level, nullptr);
        ASSERT_NE(scene, nullptr);
        m_CK->SetCurrentLevel(level);
        level->AddScene(scene);
        ASSERT_EQ(level->LaunchScene(scene), CK_OK);

        m_RenderContext = new HeadlessRenderContext(m_CK, 1280, 720);
        m_RenderManager = new HeadlessRenderManager(m_CK, m_RenderContext);
        m_CK->m_RenderManager = m_RenderManager;
        ASSERT_EQ(m_CK->GetPlayerRenderContext(), m_RenderContext);

        m_Manager = new TestModManager(m_CK);
        ASSERT_NE(m_Manager, nullptr);
        ASSERT_NE(m_Manager->Context(), nullptr);

        OnigEncoding encodings[3] = {
            ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        ASSERT_GE(onig_initialize(encodings, 3), 0);
        m_OnigOwned = true;

        ASSERT_TRUE(Host().PrepareHeadlessHostForTest());
        Host().SetTimeManagerForTest(m_CK->GetTimeManager());
        ASSERT_NE(Overlay::ImGuiCreateContext(), nullptr);
        Overlay::ImGuiContextScope imguiScope;
        ASSERT_TRUE(Host().StartRuntime());
    }

    ~BuiltinModsHost() { TearDown(); }

    void TearDown() {
        if (m_TornDown)
            return;
        m_TornDown = true;
        if (m_Manager) {
            if (auto *ctx = m_Manager->Context()) {
                ctx->ClearLifecycleFaultForTest();
                (void)ctx->Shutdown();
            }
        }
        if (m_OnigOwned) {
            onig_end();
            m_OnigOwned = false;
        }
        if (m_CK) {
            m_CK->m_RenderManager = nullptr;
            delete m_RenderManager;
            m_RenderManager = nullptr;
            delete m_RenderContext;
            m_RenderContext = nullptr;
            CKCloseContext(m_CK);
            m_CK = nullptr;
            m_Manager = nullptr;
        }
        if (!m_PreviousCwd.empty()) {
            std::error_code ec;
            std::filesystem::current_path(m_PreviousCwd, ec);
        }
        if (!m_WorkDir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(m_WorkDir, ec);
        }
    }

    ModContext &Host() { return *m_Manager->Context(); }
    ModLoader &Loader() { return Host().GetModLoader(); }
    CKContext *CK() { return m_CK; }

    static std::shared_ptr<void> SelfModuleHandle() {
        const void *mod = BML::Platform::ModuleFromAddress(
            reinterpret_cast<const void *>(&SelfModuleHandle));
        return std::shared_ptr<void>(const_cast<void *>(mod), [](void *) {});
    }

    struct ActiveMod {
        ModRecord *Record = nullptr;
        NativeMod *Native = nullptr;
        BML_ModContextHandle Context = 0;
    };

    ActiveMod LoadBuiltinMod(int(BML_CDECL *entry)(uint16_t, const BML_ModInterfaceV2 **)) {
        const BML_ModInterfaceV2 *api = nullptr;
        EXPECT_EQ(entry(BML_MOD_INTERFACE_MAJOR, &api), BML_OK);
        EXPECT_NE(api, nullptr);
        std::string diag;
        auto native = NativeMod::Query(&Host(), api, diag);
        EXPECT_NE(native, nullptr) << diag;
        NativeMod *raw = native.get();
        ModRecord *record = &native->Registration();
        EXPECT_TRUE(Loader().RegisterModForTest(record, SelfModuleHandle()));
        Loader().AttachNativeModForTest(record, std::move(native));
        BML_ModContextHandle ctx = Loader().IssueModContext(record);
        EXPECT_NE(ctx, 0u);
        {
            auto inv = Loader().EnterModCall();
            EXPECT_EQ(BML_OK, raw->Create(ctx));
        }
        Loader().AddActiveModForTest(record);
        {
            auto inv = Loader().EnterModCall();
            EXPECT_EQ(BML_OK, raw->Load()) << raw->Diagnostic();
        }
        return {record, raw, ctx};
    }

    void UnloadMod(ActiveMod &mod) {
        if (!mod.Record || !mod.Native)
            return;
        const std::string ownerId = mod.Record->GetID();
        Host().StopModWork(mod.Record);
        {
            auto inv = Loader().EnterModCall();
            EXPECT_EQ(BML_OK, mod.Native->Unload());
        }
        EXPECT_TRUE(Host().PrepareModUnload(ownerId)) << "ownerId=" << ownerId;
        Host().BehaviorInstallations().ProcessFrame();
        Host().CleanupModState(ownerId);
        mod.Native->Destroy();
        EXPECT_TRUE(Loader().UnregisterModForTest(mod.Record));
        mod = {};
    }

    struct GameplayScripts {
        CKBehavior *Ingame = nullptr;
        CKBehavior *BallNav = nullptr;
        CKBehavior *BallMgr = nullptr;
        CKBehavior *InitIngame = nullptr;
        CKBehavior *DynPos = nullptr;
        CKBehavior *NewBall = nullptr;
        CKBehavior *PhyNewBall = nullptr;
        CKBehavior *DeactivateBall = nullptr;
        CKBehavior *SetNewBall = nullptr;
        CKParameterLocal *CurTrafo = nullptr;
        CKParameterOut *NearestTrafo = nullptr;
        CKParameterLocal *BallSpeedForce = nullptr;
        CKBehavior *Events = nullptr;
        CKParameterLocal *CurSector = nullptr;
        CKBehavior *SectorMgr = nullptr;
    };

    GameplayScripts BuildGameplayScripts() {
        GameplayScripts s;

        s.Ingame = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Gameplay_Ingame")));
        EXPECT_NE(s.Ingame, nullptr);
        s.Ingame->UseGraph();
        s.Ingame->Activate(FALSE);

        // Ball Navigation subgraph with 2 Nops, 1 Op, 4 cardinal SetPhysicsForce, 1 Physics WakeUp.
        s.BallNav = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Ball Navigation")));
        EXPECT_NE(s.BallNav, nullptr);
        s.BallNav->UseGraph();
        s.Ingame->AddSubBehavior(s.BallNav);

        auto *navPin0 = s.BallNav->CreateInputParameter("Force", CKPGUID_FLOAT);
        s.BallSpeedForce = s.Ingame->CreateLocalParameter("SpeedForce", CKPGUID_FLOAT);
        float initSpeed = 10.0f;
        s.BallSpeedForce->SetValue(&initSpeed, sizeof(initSpeed));
        navPin0->SetDirectSource(s.BallSpeedForce);

        auto *nop0 = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Nop")));
        nop0->UseFunction();
        nop0->AddInput("In");
        nop0->AddOutput("Out");
        s.BallNav->AddSubBehavior(nop0);

        auto *nop1 = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Nop")));
        nop1->UseFunction();
        nop1->AddInput("In");
        nop1->AddOutput("Out");
        s.BallNav->AddSubBehavior(nop1);

        auto *op = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Op")));
        op->UseFunction();
        auto *opPin0 = op->CreateInputParameter("Mass", CKPGUID_FLOAT);
        auto *massLocal = s.BallNav->CreateLocalParameter("MassVal", CKPGUID_FLOAT);
        float mass = 5.0f;
        massLocal->SetValue(&mass, sizeof(mass));
        opPin0->SetDirectSource(massLocal);
        s.BallNav->AddSubBehavior(op);

        auto *targetLocal = s.BallNav->CreateLocalParameter("TargetBall", CKPGUID_3DENTITY);
        auto *posLocal = s.BallNav->CreateLocalParameter("ZeroPos", CKPGUID_VECTOR);
        auto *posRefLocal = s.BallNav->CreateLocalParameter("PosRef", CKPGUID_3DENTITY);
        auto *dirRefLocal = s.BallNav->CreateLocalParameter("DirRef", CKPGUID_3DENTITY);
        auto *forceLocal = s.BallNav->CreateLocalParameter("ForceVal", CKPGUID_FLOAT);
        float fVal = 15.0f;
        forceLocal->SetValue(&fVal, sizeof(fVal));

        const VxVector dirs[4] = {
            VxVector(1.0f, 0.0f, 0.0f),
            VxVector(-1.0f, 0.0f, 0.0f),
            VxVector(0.0f, 0.0f, 1.0f),
            VxVector(0.0f, 0.0f, -1.0f),
        };
        for (int i = 0; i < 4; ++i) {
            auto *spf = CKBehavior::Cast(m_CK->CreateObject(CKCID_BEHAVIOR));
            EXPECT_EQ(spf->InitFromGuid(PHYSICS_RT_PHYSICSFORCE), CK_OK);
            EXPECT_EQ(spf->UseTarget(TRUE), CK_OK);
            if (spf->GetTargetParameter()) {
                EXPECT_EQ(spf->GetTargetParameter()->SetDirectSource(targetLocal), CK_OK);
            } else {
                ADD_FAILURE() << "SetPhysicsForce missing target parameter: targetable="
                              << spf->IsTargetable() << " usingTarget=" << spf->IsUsingTarget()
                              << " compatCid=" << spf->GetCompatibleClassID()
                              << " cidType="
                              << m_CK->GetParameterManager()->ClassIDToType(
                                     spf->GetCompatibleClassID());
            }
            EXPECT_EQ(spf->GetInputParameter(0)->SetDirectSource(posLocal), CK_OK);
            EXPECT_EQ(spf->GetInputParameter(1)->SetDirectSource(posRefLocal), CK_OK);
            auto *dirLocal = s.BallNav->CreateLocalParameter("CardDir", CKPGUID_VECTOR);
            dirLocal->SetValue(&dirs[i], sizeof(VxVector));
            EXPECT_EQ(spf->GetInputParameter(2)->SetDirectSource(dirLocal), CK_OK);
            EXPECT_EQ(spf->GetInputParameter(3)->SetDirectSource(dirRefLocal), CK_OK);
            EXPECT_EQ(spf->GetInputParameter(4)->SetDirectSource(forceLocal), CK_OK);
            EXPECT_EQ(s.BallNav->AddSubBehavior(spf), CK_OK);
        }

        auto *wake = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Physics WakeUp")));
        wake->UseFunction();
        wake->AddInput("In");
        wake->AddOutput("Out");
        s.BallNav->AddSubBehavior(wake);

        // BallManager + Init Ingame -> TT Set Dynamic Position
        s.BallMgr = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("BallManager")));
        s.BallMgr->UseGraph();
        s.BallMgr->AddOutput("Out");
        s.Ingame->AddSubBehavior(s.BallMgr);

        s.NewBall = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("New Ball")));
        s.NewBall->UseGraph();
        s.NewBall->Activate(FALSE);
        s.BallMgr->AddSubBehavior(s.NewBall);

        s.PhyNewBall = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("physicalize new Ball")));
        s.PhyNewBall->UseFunction();
        s.PhyNewBall->AddInput("In");
        s.PhyNewBall->Activate(FALSE);
        s.NewBall->AddSubBehavior(s.PhyNewBall);

        s.DeactivateBall = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Deactivate Ball")));
        s.DeactivateBall->UseFunction();
        s.DeactivateBall->AddInput("In");
        s.DeactivateBall->Activate(FALSE);
        s.BallMgr->AddSubBehavior(s.DeactivateBall);

        s.InitIngame = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Init Ingame")));
        s.InitIngame->UseFunction();
        s.InitIngame->AddOutput("Out");
        s.Ingame->AddSubBehavior(s.InitIngame);

        s.DynPos = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("TT Set Dynamic Position")));
        s.DynPos->UseFunction();
        s.DynPos->AddInput("On");
        s.DynPos->AddInput("Off");
        s.DynPos->AddOutput("Out0");
        s.DynPos->AddOutput("Out1");
        s.DynPos->Activate(FALSE);
        s.Ingame->AddSubBehavior(s.DynPos);

        auto link = [&](CKBehavior *graph, CKBehaviorIO *from, CKBehaviorIO *to) {
            auto *l = CKBehaviorLink::Cast(m_CK->CreateObject(CKCID_BEHAVIORLINK));
            l->SetInBehaviorIO(from);
            l->SetOutBehaviorIO(to);
            graph->AddSubBehaviorLink(l);
        };
        link(s.Ingame, s.BallMgr->GetOutput(0), s.DynPos->GetInput(0));
        link(s.Ingame, s.InitIngame->GetOutput(0), s.DynPos->GetInput(0));

        // Trafo Manager -> set new Ball -> Switch On Parameter + Get Nearest In Group
        auto *trafoMgr = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Trafo Manager")));
        trafoMgr->UseGraph();
        s.Ingame->AddSubBehavior(trafoMgr);

        s.SetNewBall = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("set new Ball")));
        s.SetNewBall->UseGraph();
        s.SetNewBall->AddInput("In");
        trafoMgr->AddSubBehavior(s.SetNewBall);

        auto *sop = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Switch On Parameter")));
        sop->UseFunction();
        s.SetNewBall->AddSubBehavior(sop);
        auto *sopPin0 = sop->CreateInputParameter("Trafo", CKPGUID_STRING);
        s.CurTrafo = s.SetNewBall->CreateLocalParameter("CurTrafo", CKPGUID_STRING);
        s.CurTrafo->SetStringValue(const_cast<char *>("wood"));
        sopPin0->SetDirectSource(s.CurTrafo);

        auto *gnig = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Get Nearest In Group")));
        gnig->UseFunction();
        trafoMgr->AddSubBehavior(gnig);
        (void)gnig->CreateOutputParameter("NearestObj", CKPGUID_3DENTITY);
        s.NearestTrafo = gnig->CreateOutputParameter("NearestDist", CKPGUID_FLOAT);
        float dist = 10.0f;
        s.NearestTrafo->SetValue(&dist, sizeof(dist));

        // Gameplay_Events: Root.In(0) -> Identity -> Pout(0).Destination(0) = CurSector
        s.Events = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Gameplay_Events")));
        s.Events->UseGraph();
        s.Events->AddInput("In");
        s.Events->Activate(FALSE);
        auto *idBeh = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Identity")));
        idBeh->UseFunction();
        idBeh->AddInput("In");
        s.Events->AddSubBehavior(idBeh);
        auto *idPout = idBeh->CreateOutputParameter("Out", CKPGUID_INT);
        s.CurSector = s.Events->CreateLocalParameter("CurSector", CKPGUID_INT);
        int sector = 3;
        s.CurSector->SetValue(&sector, sizeof(sector));
        idPout->AddDestination(s.CurSector, FALSE);
        link(s.Events, s.Events->GetInput(0), idBeh->GetInput(0));

        // Gameplay_SectorManager top-level script
        s.SectorMgr = CKBehavior::Cast(
            m_CK->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("Gameplay_SectorManager")));
        s.SectorMgr->UseGraph();
        s.SectorMgr->SetType(CKBEHAVIORTYPE_SCRIPT);
        auto *mgrOwner = CKBeObject::Cast(
            m_CK->CreateObject(CKCID_BEOBJECT, const_cast<char *>("SectorOwner")));
        mgrOwner->AddScript(s.SectorMgr);
        m_CK->GetCurrentScene()->AddObjectToScene(mgrOwner);
        m_CK->GetCurrentScene()->AddObjectToScene(s.SectorMgr);
        m_CK->GetCurrentScene()->DeActivate(s.SectorMgr);
        s.SectorMgr->Activate(FALSE);

        return s;
    }

private:
    CKContext *m_CK = nullptr;
    HeadlessRenderContext *m_RenderContext = nullptr;
    HeadlessRenderManager *m_RenderManager = nullptr;
    TestModManager *m_Manager = nullptr;
    std::filesystem::path m_PreviousCwd;
    std::filesystem::path m_WorkDir;
    bool m_OnigOwned = false;
    bool m_TornDown = false;
};

int CountSubBehaviorsNamed(CKBehavior *graph, const char *name) {
    int count = 0;
    for (int i = 0; i < graph->GetSubBehaviorCount(); ++i) {
        CKBehavior *sub = graph->GetSubBehavior(i);
        if (sub && sub->GetName() && std::strcmp(sub->GetName(), name) == 0)
            ++count;
    }
    return count;
}

std::vector<CKParameterLocal *> FindLocalsNamed(CKBehavior *graph, const char *name, CKGUID guid) {
    std::vector<CKParameterLocal *> out;
    for (int i = 0; i < graph->GetLocalParameterCount(); ++i) {
        CKParameterLocal *p = graph->GetLocalParameter(i);
        if (p && p->GetName() && std::strcmp(p->GetName(), name) == 0 && p->GetGUID() == guid)
            out.push_back(p);
    }
    return out;
}

TEST(BuiltinModsBehavior, Behavior21ReadNodeStateEnforcesGenerationGuardAndStructSizeBounds) {
    BuiltinModsHost host;
    host.SetUp();
    auto mod = host.LoadBuiltinMod(&BML_GetModInterface_DynamicFov);

    const BML_BehaviorInterfaceV2 *iface = &BML::Api::BehaviorInterface();
    ASSERT_NE(iface, nullptr);
    ASSERT_TRUE(BML_BEHAVIOR_HAS_2_1(iface));

    BML_BehaviorSession session = nullptr;
    BML_BehaviorStatus status{};
    status.StructSize = sizeof(status);
    ASSERT_EQ(iface->OpenSession(mod.Context, &session, &status), BML_OK);
    ASSERT_NE(session, nullptr);

    auto *node = CKBehavior::Cast(
        host.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("StateProbe")));
    ASSERT_NE(node, nullptr);
    node->UseFunction();
    ASSERT_GE(node->AddOutput("Out0"), 0);
    ASSERT_GE(node->AddOutput("Out1"), 0);
    node->Activate(TRUE);
    node->ActivateOutput(1, TRUE);

    const BML_ObjectRef nodeRef = host.Host().ObjectRefs().Issue(node);
    ASSERT_NE(nodeRef.Domain, 0u);

    // Indexed IN/OUT port queries must reject expectedLayoutGeneration == 0.
    BML_BehaviorNodeState indexedState{};
    indexedState.StructSize = sizeof(indexedState);
    status = {};
    status.StructSize = sizeof(status);
    EXPECT_EQ(
        iface->ReadNodeState(session, nodeRef, 0, BML_BEHAVIOR_SLOT_OUT, 1, &indexedState, &status),
        BML_ERROR_INVALID_PARAMETER);

    // Oversized StructSize must not zero memory past sizeof(BML_BehaviorNodeState).
    struct PaddedNodeState {
        BML_BehaviorNodeState State{};
        std::array<std::uint8_t, 32> Canary{};
    } padded;
    padded.Canary.fill(0xA5);
    padded.State.StructSize = sizeof(padded);
    status = {};
    status.StructSize = sizeof(status);
    ASSERT_EQ(
        iface->ReadNodeState(session, nodeRef, 0, 0, -1, &padded.State, &status),
        BML_OK);
    EXPECT_EQ(padded.State.StructSize, sizeof(BML_BehaviorNodeState));
    EXPECT_EQ(padded.State.Active, 1u);
    EXPECT_EQ(padded.State.OutputCount, 2u);
    EXPECT_EQ(padded.State.ActiveOutputsMask, (std::uint64_t{1} << 1));
    for (std::uint8_t byte : padded.Canary)
        EXPECT_EQ(byte, 0xA5);

    ASSERT_EQ(iface->CloseSession(session), BML_OK);
    host.UnloadMod(mod);
}

TEST(BuiltinModsBehavior, DynamicFovInstallsTapSynchronouslyAndRevertsCleanlyOnUnload) {
    BuiltinModsHost host;
    host.SetUp();
    auto mod = host.LoadBuiltinMod(&BML_GetModInterface_DynamicFov);
    auto scripts = host.BuildGameplayScripts();

    auto *cam = CKTargetCamera::Cast(
        host.CK()->CreateObject(CKCID_TARGETCAMERA, const_cast<char *>("InGameCam")));
    auto *curLevel = CKDataArray::Cast(
        host.CK()->CreateObject(CKCID_DATAARRAY, const_cast<char *>("CurrentLevel")));
    auto *woodBall = CK3dObject::Cast(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Wood")));
    ASSERT_NE(cam, nullptr);
    ASSERT_NE(curLevel, nullptr);
    ASSERT_NE(woodBall, nullptr);
    curLevel->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Id"));
    curLevel->InsertColumn(-1, CKARRAYTYPE_OBJECT, const_cast<char *>("Ball"));
    curLevel->AddRow();
    curLevel->SetElementObject(0, 1, woodBall);
    woodBall->SetPosition3f(0.0f, 0.0f, 0.0f);

    host.Host().DispatchLoadObject(
        "3D Entities\\Camera.nmo", FALSE, nullptr, 0, FALSE, FALSE, FALSE, FALSE, nullptr, nullptr);
    host.Host().DispatchLoadObject(
        "3D Entities\\Gameplay.nmo", FALSE, nullptr, 0, FALSE, FALSE, FALSE, FALSE, nullptr,
        nullptr);

    Config *cfg = host.Host().GetConfig(mod.Record);
    ASSERT_NE(cfg, nullptr);
    Property *enableProp = cfg->GetProperty("Misc", "Enable");
    ASSERT_NE(enableProp, nullptr);
    enableProp->SetBoolean(true);
    host.Host().FlushConfigChanges(false, true);

    const int baseNodes = scripts.Ingame->GetSubBehaviorCount();
    const int baseLinks = scripts.Ingame->GetSubBehaviorLinkCount();
    std::vector<CKBehavior *> initialSubBehaviors;
    for (int i = 0; i < baseNodes; ++i)
        initialSubBehaviors.push_back(scripts.Ingame->GetSubBehavior(i));

    // Simulate HookLifecycle::ObjectLoad (m_CurrentBehavior != nullptr) to verify ScopedLoadWindow.
    auto *loaderBB = CKBehavior::Cast(
        host.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("ObjectLoadSim")));
    loaderBB->UseGraph();
    auto *bm = host.CK()->GetBehaviorManager();
    CKBehavior *prevCurrent = bm->m_CurrentBehavior;
    bm->m_CurrentBehavior = loaderBB;
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Ingame);
    bm->m_CurrentBehavior = prevCurrent;

    // Tap block and link must be applied synchronously during OnLoadScript.
    ASSERT_EQ(scripts.Ingame->GetSubBehaviorCount(), baseNodes + 1);
    EXPECT_EQ(scripts.Ingame->GetSubBehaviorLinkCount(), baseLinks + 1);

    CKBehavior *tapBlock = nullptr;
    for (int i = 0; i < scripts.Ingame->GetSubBehaviorCount(); ++i) {
        CKBehavior *sub = scripts.Ingame->GetSubBehavior(i);
        if (std::find(initialSubBehaviors.begin(), initialSubBehaviors.end(), sub) ==
            initialSubBehaviors.end()) {
            tapBlock = sub;
            break;
        }
    }
    ASSERT_NE(tapBlock, nullptr);

    const float baselineFov = 0.75f * 1280.0f / 720.0f;
    cam->SetFov(0.5f);
    scripts.Ingame->Activate(TRUE);
    scripts.DynPos->Activate(TRUE);
    scripts.DynPos->ActivateOutput(1, FALSE);
    host.CK()->GetTimeManager()->SetLastDeltaTime(16.0f);

    auto invokeOnProcess = [&]() {
        ASSERT_NE(mod.Native->Callbacks().OnProcess, nullptr);
        auto inv = host.Loader().EnterModCall();
        EXPECT_EQ(BML_OK, mod.Native->Callbacks().OnProcess(mod.Native->Instance(), mod.Context));
    };

    // Frame 1 initializes baseline FOV and activates dynamic tracking.
    invokeOnProcess();
    EXPECT_NEAR(cam->GetFov(), baselineFov, 1e-4f);

    // Mutate Gameplay_Ingame root locals (bumping root LayoutGeneration); DynamicFov's
    // script-level LiveNode::FromScript handle must remain valid and continue updating FOV.
    ASSERT_NE(scripts.Ingame->CreateLocalParameter("ForeignLocal", CKPGUID_INT), nullptr);
    woodBall->SetPosition3f(10.0f, 0.0f, 0.0f);
    host.CK()->GetTimeManager()->SetLastDeltaTime(16.0f);
    invokeOnProcess();
    EXPECT_GT(cam->GetFov(), baselineFov + 1e-3f);

    // Triggering the BallManager.Out(0) Tap hook schedules SetInactive for the next tick,
    // which resets m_IsActive so the next OnProcess snaps FOV back to baseline.
    host.CK()->GetTimeManager()->OnCKPlay();
    const CKDWORD tickBefore = host.CK()->GetTimeManager()->GetMainTickCount();
    tapBlock->Activate(TRUE);
    tapBlock->ActivateInput(0, TRUE);
    tapBlock->Execute(16.0f);
    host.CK()->GetTimeManager()->PreProcess();
    EXPECT_GT(host.CK()->GetTimeManager()->GetMainTickCount(), tickBefore);
    host.CK()->GetTimeManager()->SetLastDeltaTime(16.0f);
    host.Host().OnProcess();
    invokeOnProcess();
    EXPECT_NEAR(cam->GetFov(), baselineFov, 1e-4f);

    // Raise FOV again, then disable Misc/Enable and verify OnConfigChanged restores baseline FOV.
    woodBall->SetPosition3f(25.0f, 0.0f, 0.0f);
    host.CK()->GetTimeManager()->SetLastDeltaTime(16.0f);
    invokeOnProcess();
    EXPECT_GT(cam->GetFov(), baselineFov + 1e-3f);

    enableProp->SetBoolean(false);
    host.Host().FlushConfigChanges(false, true);
    EXPECT_NEAR(cam->GetFov(), baselineFov, 1e-4f);

    enableProp->SetBoolean(true);
    host.Host().FlushConfigChanges(false, true);
    invokeOnProcess();
    woodBall->SetPosition3f(45.0f, 0.0f, 0.0f);
    invokeOnProcess();
    ASSERT_GT(cam->GetFov(), baselineFov + 1e-3f);

    host.Host().OnPreExitLevel();
    EXPECT_NEAR(cam->GetFov(), baselineFov, 1e-4f);

    invokeOnProcess();
    woodBall->SetPosition3f(60.0f, 0.0f, 0.0f);
    invokeOnProcess();
    ASSERT_GT(cam->GetFov(), baselineFov + 1e-3f);

    ASSERT_NE(scripts.DynPos->CreateLocalParameter("Changed Layout", CKPGUID_INT), nullptr);
    invokeOnProcess();
    EXPECT_NEAR(cam->GetFov(), baselineFov, 1e-4f);

    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Ingame);
    scripts.Ingame->Activate(TRUE);
    scripts.DynPos->Activate(TRUE);
    scripts.DynPos->ActivateOutput(1, FALSE);
    invokeOnProcess();
    woodBall->SetPosition3f(80.0f, 0.0f, 0.0f);
    invokeOnProcess();
    ASSERT_GT(cam->GetFov(), baselineFov + 1e-3f);

    host.Host().StopModWork(mod.Record);
    void *engine = nullptr;
    ASSERT_EQ(BML::Engine::Detail::Api()->BorrowContext(mod.Context, &engine), BML_ERROR_FROZEN);
    EXPECT_NEAR(cam->GetFov(), baselineFov, 1e-4f);

    host.UnloadMod(mod);
    EXPECT_EQ(scripts.Ingame->GetSubBehaviorCount(), baseNodes);
    EXPECT_EQ(scripts.Ingame->GetSubBehaviorLinkCount(), baseLinks);
}

TEST(BuiltinModsBehavior, CameraFovRetirementGuardsOwnerAndObjectGenerations) {
    BuiltinModsHost host;
    host.SetUp();
    auto first = host.LoadBuiltinMod(&BML_GetModInterface_DynamicFov);
    auto second = host.LoadBuiltinMod(&BML_GetModInterface_DebugUtilities);
    const auto *engine = BML::Engine::Detail::Api();
    ASSERT_TRUE(BML_IFACE_HAS(engine, BML_EngineInterface, SetCameraFovOverride));
    ASSERT_TRUE(BML_IFACE_HAS(engine, BML_EngineInterface, ClearCameraFovOverride));
    auto *camera = CKCamera::Cast(host.CK()->CreateObject(CKCID_TARGETCAMERA, "Old Camera"));
    ASSERT_NE(camera, nullptr);
    BML_ObjectRef old{};
    ASSERT_EQ(engine->ReferenceObject(first.Context, camera, &old), BML_OK);
    ASSERT_EQ(engine->SetCameraFovOverride(first.Context, old, 1.5f, 0.75f), BML_OK);
    ASSERT_EQ(engine->SetCameraFovOverride(second.Context, old, 1.6f, 0.8f), BML_OK);
    host.Host().StopModWork(first.Record);
    host.Host().StopModWork(first.Record);
    EXPECT_FLOAT_EQ(camera->GetFov(), 1.6f);
    host.Host().RetireFailedModOwner(second.Record->GetID());
    EXPECT_FLOAT_EQ(camera->GetFov(), 1.6f);

    host.Host().ResetVirtoolsWorld();
    EXPECT_FLOAT_EQ(camera->GetFov(), 0.8f);
    camera->SetFov(0.9f);
    EXPECT_EQ(engine->SetCameraFovOverride(second.Context, old, 1.7f, 0.8f),
              BML_ERROR_OBJECT_INVALID);
    BML_ObjectRef current{};
    ASSERT_EQ(engine->ReferenceObject(second.Context, camera, &current), BML_OK);
    EXPECT_NE(old.Generation, current.Generation);
    ASSERT_EQ(engine->SetCameraFovOverride(second.Context, current, 1.7f, 0.9f), BML_OK);
    const CK_ID removed = camera->GetID();
    host.Host().VirtoolsObjectsToBeDeleted(&removed, 1);
    ASSERT_EQ(host.CK()->DestroyObject(camera), CK_OK);
    auto *replacement = CKCamera::Cast(host.CK()->CreateObject(CKCID_TARGETCAMERA, "New Camera"));
    ASSERT_NE(replacement, nullptr);
    replacement->SetFov(1.1f);

    BML_ObjectRef replacementRef{};
    ASSERT_EQ(engine->ReferenceObject(second.Context, replacement, &replacementRef), BML_OK);
    ASSERT_EQ(engine->SetCameraFovOverride(second.Context, replacementRef, 1.5f, 1.1f), BML_OK);
    replacement->SetFov(1.2f);
    host.UnloadMod(first);
    host.UnloadMod(second);
    EXPECT_FLOAT_EQ(replacement->GetFov(), 1.2f);
}

void VerifyBallStickyAndDebugUtilitiesCoexistence(bool debugFirst) {
    BuiltinModsHost host;
    host.SetUp();

    auto *curLevel = CKDataArray::Cast(
        host.CK()->CreateObject(CKCID_DATAARRAY, const_cast<char *>("CurrentLevel")));
    ASSERT_NE(curLevel, nullptr);
    curLevel->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Id"));
    curLevel->InsertColumn(-1, CKARRAYTYPE_OBJECT, const_cast<char *>("Ball"));
    curLevel->AddRow();
    auto *stickyBall = CK3dObject::Cast(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Sticky")));
    auto *woodBall = CK3dObject::Cast(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Wood")));
    ASSERT_NE(stickyBall, nullptr);
    ASSERT_NE(woodBall, nullptr);
    curLevel->SetElementObject(0, 1, stickyBall);

    auto *physBalls = CKDataArray::Cast(
        host.CK()->CreateObject(CKCID_DATAARRAY, const_cast<char *>("Physicalize_GameBall")));
    ASSERT_NE(physBalls, nullptr);
    physBalls->InsertColumn(-1, CKARRAYTYPE_STRING, const_cast<char *>("Name"));
    for (int col = 1; col <= 7; ++col) {
        std::string colName = "Col" + std::to_string(col);
        physBalls->InsertColumn(-1, CKARRAYTYPE_FLOAT, const_cast<char *>(colName.c_str()));
    }
    physBalls->AddRow();
    physBalls->SetElementStringValue(0, 0, const_cast<char *>("Ball_Sticky"));
    float stickyBaseForce = 10.0f;
    physBalls->SetElementValue(0, 7, &stickyBaseForce, sizeof(stickyBaseForce));
    physBalls->AddRow();
    physBalls->SetElementStringValue(1, 0, const_cast<char *>("Ball_Wood"));
    float woodBaseForce = 12.0f;
    physBalls->SetElementValue(1, 7, &woodBaseForce, sizeof(woodBaseForce));

    BuiltinModsHost::ActiveMod debugMod;
    BuiltinModsHost::ActiveMod stickyMod;
    if (debugFirst) {
        debugMod = host.LoadBuiltinMod(&BML_GetModInterface_DebugUtilities);
        stickyMod = host.LoadBuiltinMod(&BML_GetModInterface_BallSticky);
    } else {
        stickyMod = host.LoadBuiltinMod(&BML_GetModInterface_BallSticky);
        debugMod = host.LoadBuiltinMod(&BML_GetModInterface_DebugUtilities);
    }

    auto scripts = host.BuildGameplayScripts();
    const int baseNodes = scripts.BallNav->GetSubBehaviorCount();
    const int baseLinks = scripts.BallNav->GetSubBehaviorLinkCount();
    const int baseLocals = scripts.BallNav->GetLocalParameterCount();

    // Dispatch inside simulated ObjectLoad BB execution (m_CurrentBehavior != nullptr).
    auto *loaderBB = CKBehavior::Cast(
        host.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("ObjectLoadSim")));
    loaderBB->UseGraph();
    auto *bm = host.CK()->GetBehaviorManager();
    CKBehavior *prevCurrent = bm->m_CurrentBehavior;
    bm->m_CurrentBehavior = loaderBB;
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Ingame);
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Events);
    bm->m_CurrentBehavior = prevCurrent;

    // BallSticky: 8 KeepActive + 8 PerSecond + 8 SetPhysicsImpulse = 24 nodes, 32 links, 4 locals.
    // DebugUtilities: 2 Key Event + 2 SetPhysicsForce = 4 nodes, 14 links, 4 locals.
    EXPECT_EQ(scripts.BallNav->GetSubBehaviorCount(), baseNodes + 28);
    EXPECT_EQ(scripts.BallNav->GetSubBehaviorLinkCount(), baseLinks + 46);
    EXPECT_EQ(scripts.BallNav->GetLocalParameterCount(), baseLocals + 8);
    EXPECT_EQ(CountSubBehaviorsNamed(scripts.BallNav, "Keep Active"), 8);
    EXPECT_EQ(CountSubBehaviorsNamed(scripts.BallNav, "Per Second"), 8);
    EXPECT_EQ(CountSubBehaviorsNamed(scripts.BallNav, "SetPhysicsImpulse"), 8);
    EXPECT_EQ(CountSubBehaviorsNamed(scripts.BallNav, "Key Event"), 2);
    EXPECT_EQ(CountSubBehaviorsNamed(scripts.BallNav, "SetPhysicsForce"), 6);

    // Verify duplicate Force locals created by BallSticky start at +90 / -90
    // and toggle to 0 / 0 when switching from Ball_Sticky to Ball_Wood on OnProcess.
    auto forceLocals = FindLocalsNamed(scripts.BallNav, "Force", CKPGUID_FLOAT);
    ASSERT_EQ(forceLocals.size(), 2u);
    float f0 = 0.0f;
    float f1 = 0.0f;
    ASSERT_EQ(forceLocals[0]->GetValue(&f0), CK_OK);
    ASSERT_EQ(forceLocals[1]->GetValue(&f1), CK_OK);
    EXPECT_FLOAT_EQ(f0, 90.0f);
    EXPECT_FLOAT_EQ(f1, -90.0f);

    host.Host().OnStartLevel();
    curLevel->SetElementObject(0, 1, woodBall);
    ASSERT_NE(stickyMod.Native->Callbacks().OnProcess, nullptr);
    {
        auto inv = host.Loader().EnterModCall();
        EXPECT_EQ(BML_OK, stickyMod.Native->Callbacks().OnProcess(
                              stickyMod.Native->Instance(), stickyMod.Context));
    }
    ASSERT_EQ(forceLocals[0]->GetValue(&f0), CK_OK);
    ASSERT_EQ(forceLocals[1]->GetValue(&f1), CK_OK);
    EXPECT_FLOAT_EQ(f0, 0.0f);
    EXPECT_FLOAT_EQ(f1, 0.0f);

    curLevel->SetElementObject(0, 1, stickyBall);
    {
        auto inv = host.Loader().EnterModCall();
        EXPECT_EQ(BML_OK, stickyMod.Native->Callbacks().OnProcess(
                              stickyMod.Native->Instance(), stickyMod.Context));
    }
    ASSERT_EQ(forceLocals[0]->GetValue(&f0), CK_OK);
    ASSERT_EQ(forceLocals[1]->GetValue(&f1), CK_OK);
    EXPECT_FLOAT_EQ(f0, 90.0f);
    EXPECT_FLOAT_EQ(f1, -90.0f);

    // Verify DebugUtilities Up/Down KEY locals start at 0 (cheats off) and update on cheat toggle.
    auto upKeys = FindLocalsNamed(scripts.BallNav, "Up", CKPGUID_KEY);
    auto downKeys = FindLocalsNamed(scripts.BallNav, "Down", CKPGUID_KEY);
    ASSERT_EQ(upKeys.size(), 1u);
    ASSERT_EQ(downKeys.size(), 1u);
    int kUp = -1;
    int kDown = -1;
    ASSERT_EQ(upKeys[0]->GetValue(&kUp), CK_OK);
    ASSERT_EQ(downKeys[0]->GetValue(&kDown), CK_OK);
    EXPECT_EQ(kUp, 0);
    EXPECT_EQ(kDown, 0);

    host.Host().EnableCheat(true);
    ASSERT_EQ(upKeys[0]->GetValue(&kUp), CK_OK);
    ASSERT_EQ(downKeys[0]->GetValue(&kDown), CK_OK);
    EXPECT_EQ(kUp, static_cast<int>(BML::Key::F1));
    EXPECT_EQ(kDown, static_cast<int>(BML::Key::F2));

    // Verify DebugUtilities::ChangeBallSpeed updates Ball Navigation Pin 0 real source
    // even after both DebugUtilities and BallSticky mutated Ball Navigation locals.
    EXPECT_EQ(host.Host().ExecuteCommandLine("speed 3"), 0);
    float ballSpeedForce = 0.0f;
    ASSERT_EQ(scripts.BallSpeedForce->GetValue(&ballSpeedForce), CK_OK);
    EXPECT_FLOAT_EQ(ballSpeedForce, 30.0f);

    EXPECT_EQ(host.Host().ExecuteCommandLine("speed 1"), 0);
    ASSERT_EQ(scripts.BallSpeedForce->GetValue(&ballSpeedForce), CK_OK);
    EXPECT_FLOAT_EQ(ballSpeedForce, 10.0f);

    host.Host().EnableCheat(false);
    ASSERT_EQ(upKeys[0]->GetValue(&kUp), CK_OK);
    ASSERT_EQ(downKeys[0]->GetValue(&kDown), CK_OK);
    EXPECT_EQ(kUp, 0);
    EXPECT_EQ(kDown, 0);

    // Verify level reload on a fresh Gameplay_Ingame produces exact same counts (zero duplicates).
    // Destroy the previous scripts first so TryFind("Gameplay_Ingame") resolves the current script.
    CK_ID oldIds[2] = {scripts.Ingame->GetID(), scripts.Events->GetID()};
    host.Host().VirtoolsObjectsToBeDeleted(oldIds, 2);
    ASSERT_EQ(host.CK()->DestroyObject(scripts.Ingame), CK_OK);
    ASSERT_EQ(host.CK()->DestroyObject(scripts.Events), CK_OK);

    auto scripts2 = host.BuildGameplayScripts();
    const int baseNodes2 = scripts2.BallNav->GetSubBehaviorCount();
    const int baseLinks2 = scripts2.BallNav->GetSubBehaviorLinkCount();
    const int baseLocals2 = scripts2.BallNav->GetLocalParameterCount();
    bm->m_CurrentBehavior = loaderBB;
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts2.Ingame);
    bm->m_CurrentBehavior = prevCurrent;
    EXPECT_EQ(scripts2.BallNav->GetSubBehaviorCount(), baseNodes2 + 28);
    EXPECT_EQ(scripts2.BallNav->GetSubBehaviorLinkCount(), baseLinks2 + 46);
    EXPECT_EQ(scripts2.BallNav->GetLocalParameterCount(), baseLocals2 + 8);

    // Unload BallSticky (removes 4 locals from Ball Navigation, bumping LayoutGeneration again)
    // and verify DebugUtilities::ChangeBallSpeed still rebinds and writes speed cleanly.
    host.UnloadMod(stickyMod);
    EXPECT_EQ(scripts2.BallNav->GetSubBehaviorCount(), baseNodes2 + 4);
    EXPECT_EQ(scripts2.BallNav->GetSubBehaviorLinkCount(), baseLinks2 + 14);
    EXPECT_EQ(scripts2.BallNav->GetLocalParameterCount(), baseLocals2 + 4);

    host.Host().EnableCheat(true);
    EXPECT_EQ(host.Host().ExecuteCommandLine("speed 2"), 0);
    ASSERT_EQ(scripts2.BallSpeedForce->GetValue(&ballSpeedForce), CK_OK);
    EXPECT_FLOAT_EQ(ballSpeedForce, 20.0f);

    // Disabling cheat must restore speed to 1x via OnCheatChanged.
    host.Host().EnableCheat(false);
    ASSERT_EQ(scripts2.BallSpeedForce->GetValue(&ballSpeedForce), CK_OK);
    EXPECT_FLOAT_EQ(ballSpeedForce, 10.0f);

    host.UnloadMod(debugMod);
    EXPECT_EQ(scripts2.BallNav->GetSubBehaviorCount(), baseNodes2);
    EXPECT_EQ(scripts2.BallNav->GetSubBehaviorLinkCount(), baseLinks2);
    EXPECT_EQ(scripts2.BallNav->GetLocalParameterCount(), baseLocals2);
}

TEST(BuiltinModsBehavior, BallStickyAndDebugUtilitiesCoexistDebugFirst) {
    VerifyBallStickyAndDebugUtilitiesCoexistence(true);
}

TEST(BuiltinModsBehavior, BallStickyAndDebugUtilitiesCoexistStickyFirst) {
    VerifyBallStickyAndDebugUtilitiesCoexistence(false);
}

TEST(BuiltinModsBehavior, BallStickySkipsAnAmbiguousForceDirection) {
    BuiltinModsHost host;
    host.SetUp();
    auto sticky = host.LoadBuiltinMod(&BML_GetModInterface_BallSticky);
    const auto scripts = host.BuildGameplayScripts();

    CKParameter *first = nullptr;
    int changed = 0;
    for (int index = 0; index < scripts.BallNav->GetSubBehaviorCount(); ++index) {
        auto *node = scripts.BallNav->GetSubBehavior(index);
        if (std::strcmp(node->GetName(), "SetPhysicsForce") != 0)
            continue;
        auto *source = node->GetInputParameter(2)->GetRealSource();
        ASSERT_NE(source, nullptr);
        if (first) {
            ASSERT_NE(first, source);
            ASSERT_EQ(source->CopyValue(first, FALSE), CK_OK);
            ++changed;
            break;
        }
        first = source;
    }
    ASSERT_EQ(changed, 1);
    const int nodes = scripts.BallNav->GetSubBehaviorCount();
    const int links = scripts.BallNav->GetSubBehaviorLinkCount();
    const int locals = scripts.BallNav->GetLocalParameterCount();
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Ingame);

    EXPECT_EQ(scripts.BallNav->GetSubBehaviorCount(), nodes);
    EXPECT_EQ(scripts.BallNav->GetSubBehaviorLinkCount(), links);
    EXPECT_EQ(scripts.BallNav->GetLocalParameterCount(), locals);
    host.UnloadMod(sticky);
}

TEST(BuiltinModsBehavior, NewSpawnAndDualBallControlBindLiveHandlesAcrossScripts) {
    BuiltinModsHost host;
    host.SetUp();
    auto newSpawn = host.LoadBuiltinMod(&BML_GetModInterface_NewSpawn);
    auto dualBall = host.LoadBuiltinMod(&BML_GetModInterface_DualBallControl);
    auto scripts = host.BuildGameplayScripts();

    // Register Coll Detection ID attribute and Physicalize_GameBall rows so DualBallControl's
    // Balls.nmo handler exercises BML::Engine::SetAttributeInt on the copied dual balls.
    CKAttributeManager *am = host.CK()->GetAttributeManager();
    ASSERT_NE(am, nullptr);
    const CKAttributeType collIdAttr = am->RegisterNewAttributeType(
        const_cast<char *>("Coll Detection ID"), CKPGUID_INT);
    ASSERT_GE(collIdAttr, 0);

    auto *paperBall = CK3dObject::Cast(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Paper")));
    auto *woodBall = CK3dObject::Cast(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Wood")));
    auto *stoneBall = CK3dObject::Cast(
        host.CK()->CreateObject(CKCID_3DOBJECT, const_cast<char *>("Ball_Stone")));
    ASSERT_NE(paperBall, nullptr);
    ASSERT_NE(woodBall, nullptr);
    ASSERT_NE(stoneBall, nullptr);

    auto *physBalls = CKDataArray::Cast(
        host.CK()->CreateObject(CKCID_DATAARRAY, const_cast<char *>("Physicalize_GameBall")));
    ASSERT_NE(physBalls, nullptr);
    physBalls->InsertColumn(-1, CKARRAYTYPE_STRING, const_cast<char *>("Name"));
    for (int col = 1; col <= 7; ++col) {
        std::string colName = "Col" + std::to_string(col);
        physBalls->InsertColumn(-1, CKARRAYTYPE_FLOAT, const_cast<char *>(colName.c_str()));
    }
    const char *ballNames[3] = {"Ball_Paper", "Ball_Wood", "Ball_Stone"};
    for (int r = 0; r < 3; ++r) {
        physBalls->AddRow();
        physBalls->SetElementStringValue(r, 0, const_cast<char *>(ballNames[r]));
        float v = 1.0f;
        for (int col = 1; col <= 7; ++col)
            physBalls->SetElementValue(r, col, &v, sizeof(v));
    }

    host.Host().DispatchLoadObject(
        "3D Entities\\Balls.nmo", FALSE, nullptr, 0, FALSE, FALSE, FALSE, FALSE, nullptr, nullptr);

    auto *woodDual = host.Host().Get3dObjectByName("Ball_Wood_Dual");
    auto *stoneDual = host.Host().Get3dObjectByName("Ball_Stone_Dual");
    ASSERT_NE(woodDual, nullptr);
    ASSERT_NE(stoneDual, nullptr);
    ASSERT_TRUE(woodDual->HasAttribute(collIdAttr));
    ASSERT_TRUE(stoneDual->HasAttribute(collIdAttr));
    int woodCollId = -1;
    int stoneCollId = -1;
    ASSERT_EQ(woodDual->GetAttributeParameter(collIdAttr)->GetValue(&woodCollId), CK_OK);
    ASSERT_EQ(stoneDual->GetAttributeParameter(collIdAttr)->GetValue(&stoneCollId), CK_OK);
    EXPECT_EQ(woodCollId, 1);
    EXPECT_EQ(stoneCollId, 2);

    // Dispatch both Gameplay_Ingame and Gameplay_Events under ScopedLoadWindow.
    auto *loaderBB = CKBehavior::Cast(
        host.CK()->CreateObject(CKCID_BEHAVIOR, const_cast<char *>("ObjectLoadSim")));
    loaderBB->UseGraph();
    auto *bm = host.CK()->GetBehaviorManager();
    CKBehavior *prevCurrent = bm->m_CurrentBehavior;
    bm->m_CurrentBehavior = loaderBB;
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Ingame);
    host.Host().DispatchLoadScript("3D Entities\\Gameplay.nmo", scripts.Events);
    bm->m_CurrentBehavior = prevCurrent;

    // Exercise NewSpawn's OnPostStartMenu and `nsp` command reading Gameplay_Events CurSector.
    auto *camRef = CK3dEntity::Cast(
        host.CK()->CreateObject(CKCID_3DENTITY, const_cast<char *>("Cam_OrientRef")));
    auto *curLevel = CKDataArray::Cast(
        host.CK()->CreateObject(CKCID_DATAARRAY, const_cast<char *>("CurrentLevel")));
    auto *ingameParam = CKDataArray::Cast(
        host.CK()->CreateObject(CKCID_DATAARRAY, const_cast<char *>("IngameParameter")));
    ASSERT_NE(camRef, nullptr);
    ASSERT_NE(curLevel, nullptr);
    ASSERT_NE(ingameParam, nullptr);
    curLevel->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Id"));
    curLevel->InsertColumn(-1, CKARRAYTYPE_OBJECT, const_cast<char *>("Ball"));
    curLevel->AddRow();
    curLevel->SetElementObject(0, 1, woodBall);
    for (int col = 0; col < 3; ++col) {
        std::string colName = "P" + std::to_string(col);
        ingameParam->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>(colName.c_str()));
    }
    ingameParam->AddRow();

    auto *resetpoints = CKDataArray::Cast(host.CK()->CreateObject(CKCID_DATAARRAY, "ResetPoints"));
    ASSERT_NE(resetpoints, nullptr);
    resetpoints->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "Reset", CKPGUID_MATRIX);
    for (int i = 0; i < 3; ++i)
        resetpoints->AddRow();

    host.Host().OnPostStartMenu();
    host.Host().OnStartLevel();
    host.Host().EnableCheat(true);
    EXPECT_EQ(host.Host().ExecuteCommandLine("nsp"), 0);

    // Verify BML::Behavior 2.1 LiveNode / LiveSlot directly through the production interface.
    auto opened = BML::Behavior::Session::Open(newSpawn.Context);
    ASSERT_TRUE(opened);
    auto session = std::move(opened).Value();
    auto evGraph = session.Inspect(scripts.Events);
    ASSERT_TRUE(evGraph);
    auto next = evGraph->FindNext(evGraph->Root().In(0));
    ASSERT_TRUE(next);
    auto sectorSlot = next->Pout(0).Destination(0);
    ASSERT_TRUE(sectorSlot);
    EXPECT_EQ(sectorSlot.ReadAs<std::int32_t>(session).Value(), 3);
    auto writeSector = sectorSlot.Write(session, std::int32_t{5});
    ASSERT_TRUE(writeSector) << "code=" << writeSector.Code()
                             << " msg=" << writeSector.GetStatus().Message;
    int storedSector = 0;
    ASSERT_EQ(scripts.CurSector->GetValue(&storedSector), CK_OK);
    EXPECT_EQ(storedSector, 5);

    // Verify physicalize new Ball activates both itself and its parent "New Ball".
    auto inGraph = session.Inspect(scripts.Ingame);
    ASSERT_TRUE(inGraph);
    auto bmNode = inGraph->FindFirst("BallManager");
    ASSERT_TRUE(bmNode);
    auto bmGraph = inGraph->Inspect(*bmNode);
    ASSERT_TRUE(bmGraph);
    auto nbNode = bmGraph->FindFirst("New Ball");
    ASSERT_TRUE(nbNode);
    auto nbGraph = bmGraph->Inspect(*nbNode);
    ASSERT_TRUE(nbGraph);
    auto phyNode = nbGraph->FindFirst("physicalize new Ball");
    ASSERT_TRUE(phyNode);
    ASSERT_TRUE(phyNode->Live().ActivateInput(session, 0, true, true));
    EXPECT_TRUE(scripts.PhyNewBall->IsInputActive(0));
    EXPECT_TRUE(scripts.PhyNewBall->IsActive());
    EXPECT_TRUE(scripts.NewBall->IsActive());

    // Verify Gameplay_SectorManager scene reset activation.
    auto mgrRef = session.Reference(scripts.SectorMgr);
    ASSERT_TRUE(mgrRef);
    ASSERT_TRUE(BML::Behavior::LiveNode::FromScript(mgrRef.Value()).ActivateSceneReset(session));
    EXPECT_TRUE(host.CK()->GetCurrentScene()->IsObjectActive(scripts.SectorMgr));

    // Destroying Gameplay_Events invalidates previously bound LiveSlot and LiveNode handles.
    const auto evLive = evGraph->Root().Live();
    CK_ID eventsId = scripts.Events->GetID();
    host.Host().VirtoolsObjectsToBeDeleted(&eventsId, 1);
    ASSERT_EQ(host.CK()->DestroyObject(scripts.Events), CK_OK);
    EXPECT_EQ(sectorSlot.ReadAs<std::int32_t>(session).Code(), BML_ERROR_OBJECT_INVALID);
    EXPECT_EQ(evLive.IsActive(session).Code(), BML_ERROR_OBJECT_INVALID);

    host.UnloadMod(dualBall);
    host.UnloadMod(newSpawn);
}

} // namespace
