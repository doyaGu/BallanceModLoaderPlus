#pragma once

#include <CKAll.h>

namespace BML::Test {

template <class Base>
class Stub3dEntity : public Base {
public:
    Stub3dEntity(CKContext *ctx, CK_CLASSID classId)
        : m_ClassId(classId),
          m_World(VxMatrix::Identity()),
          m_InverseWorld(VxMatrix::Identity()),
          m_Position(0.0f, 0.0f, 0.0f) {
#if !BML_RUNTIME_SDL
        // The Virtools SDK's default CKObject and CKBeObject constructors leave
        // these fields uninitialized. CK owns the registered object's name.
        this->m_ID = 0;
        this->m_Name = nullptr;
        this->m_ObjectFlags = CK_OBJECT_VISIBLE;
        this->m_Context = nullptr;
        this->m_ScriptArray = nullptr;
        this->m_LastFrameMessages = nullptr;
        this->m_Waiting = 0;
        this->m_Priority = 0;
        this->m_LastExecutionTime = 0.0f;
#endif
        if (this->m_ID == 0 && ctx && ctx->m_ObjectManager) {
            this->m_Context = ctx;
            this->m_ID = ctx->m_ObjectManager->RegisterObject(this);
        }
    }

    CK_CLASSID GetClassID() override { return m_ClassId; }

    // CKRenderObject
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

    // CK3dEntity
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
    void SetPosition3f(float X, float Y, float Z, CK3dEntity * = nullptr, CKBOOL = FALSE) override {
        m_Position.Set(X, Y, Z);
    }
    void SetPosition(const VxVector *Pos, CK3dEntity * = nullptr, CKBOOL = FALSE) override {
        if (Pos)
            m_Position = *Pos;
    }
    void GetPosition(VxVector *Pos, CK3dEntity * = nullptr) const override {
        if (Pos)
            *Pos = m_Position;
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
    void SetLocalMatrix(const VxMatrix &Mat, CKBOOL = FALSE) override { m_World = Mat; }
    const VxMatrix &GetLocalMatrix() const override { return m_World; }
    void SetWorldMatrix(const VxMatrix &Mat, CKBOOL = FALSE) override { m_World = Mat; }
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

class Stub3dObject final : public Stub3dEntity<CK3dObject> {
public:
    using Stub3dEntity<CK3dObject>::Stub3dEntity;
};

class StubTargetCamera final : public Stub3dEntity<CKTargetCamera> {
public:
    using Stub3dEntity<CKTargetCamera>::Stub3dEntity;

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
    float m_Fov = 0.5f;
    CK3dEntity *m_Target = nullptr;
};

inline CKObject *CreateStub3dEntity(CKContext *ctx) {
    return new Stub3dObject(ctx, CKCID_3DENTITY);
}
inline CKObject *CreateStub3dObject(CKContext *ctx) {
    return new Stub3dObject(ctx, CKCID_3DOBJECT);
}
inline CKObject *CreateStubCamera(CKContext *ctx) {
    return new StubTargetCamera(ctx, CKCID_CAMERA);
}
inline CKObject *CreateStubTargetCamera(CKContext *ctx) {
    return new StubTargetCamera(ctx, CKCID_TARGETCAMERA);
}

inline CKSTRING StubRenderObjectName() { return const_cast<CKSTRING>("RenderObject"); }
inline CKSTRING Stub3dEntityName() { return const_cast<CKSTRING>("3DEntity"); }
inline CKSTRING Stub3dObjectName() { return const_cast<CKSTRING>("3DObject"); }
inline CKSTRING StubCameraName() { return const_cast<CKSTRING>("Camera"); }
inline CKSTRING StubTargetCameraName() { return const_cast<CKSTRING>("TargetCamera"); }

inline void RegisterStub3dClasses() {
    CKClassRegister(CKCID_RENDEROBJECT, CKCID_BEOBJECT, nullptr, nullptr, StubRenderObjectName,
                    nullptr, nullptr);
    CKClassRegister(CKCID_3DENTITY, CKCID_RENDEROBJECT, nullptr, CreateStub3dEntity,
                    Stub3dEntityName, nullptr, nullptr);
    CKClassRegisterAssociatedParameter(CKCID_3DENTITY, CKPGUID_3DENTITY);
    CKClassRegister(CKCID_3DOBJECT, CKCID_3DENTITY, nullptr, CreateStub3dObject, Stub3dObjectName,
                    nullptr, nullptr);
    CKClassRegisterAssociatedParameter(CKCID_3DOBJECT, CKPGUID_3DENTITY);
    CKClassRegister(CKCID_CAMERA, CKCID_3DENTITY, nullptr, CreateStubCamera, StubCameraName,
                    nullptr, nullptr);
    CKClassRegister(CKCID_TARGETCAMERA, CKCID_CAMERA, nullptr, CreateStubTargetCamera,
                    StubTargetCameraName, nullptr, nullptr);
    CKBuildClassHierarchyTable();
}

} // namespace BML::Test
