#ifndef BML_SCRIPTCALLBACKEVENTS_H
#define BML_SCRIPTCALLBACKEVENTS_H

#include <memory>
#include <string>
#include <vector>
#include "BML/Types.h"
#include "BML/Config.h"
#include "BML/Events.h"

#include "Console/CommandRecord.h"
#include "Loader/ModRecord.h"

namespace BML {
struct ScriptRuntimeScope;

enum ScriptGameEvent {
    ScriptGameEventPreStartMenu = 0,
    ScriptGameEventPostStartMenu = 1,
    ScriptGameEventExitGame = 2,
    ScriptGameEventPreLoadLevel = 3,
    ScriptGameEventPostLoadLevel = 4,
    ScriptGameEventStartLevel = 5,
    ScriptGameEventPreResetLevel = 6,
    ScriptGameEventPostResetLevel = 7,
    ScriptGameEventPauseLevel = 8,
    ScriptGameEventUnpauseLevel = 9,
    ScriptGameEventPreExitLevel = 10,
    ScriptGameEventPostExitLevel = 11,
    ScriptGameEventPreNextLevel = 12,
    ScriptGameEventPostNextLevel = 13,
    ScriptGameEventDead = 14,
    ScriptGameEventPreEndLevel = 15,
    ScriptGameEventPostEndLevel = 16,
    ScriptGameEventCounterActive = 17,
    ScriptGameEventCounterInactive = 18,
    ScriptGameEventBallNavActive = 19,
    ScriptGameEventBallNavInactive = 20,
    ScriptGameEventCamNavActive = 21,
    ScriptGameEventCamNavInactive = 22,
    ScriptGameEventBallOff = 23,
    ScriptGameEventPreCheckpointReached = 24,
    ScriptGameEventPostCheckpointReached = 25,
    ScriptGameEventLevelFinish = 26,
    ScriptGameEventGameOver = 27,
    ScriptGameEventExtraPoint = 28,
    ScriptGameEventPreSubLife = 29,
    ScriptGameEventPostSubLife = 30,
    ScriptGameEventPreLifeUp = 31,
    ScriptGameEventPostLifeUp = 32,
    ScriptGameEventCount
};

const char *GetScriptGameEventName(int event);

enum ScriptCommandEventPhase {
    ScriptCommandEventPre,
    ScriptCommandEventPost,
    ScriptCommandEventExecute,
    ScriptCommandEventComplete
};

class ScriptRenderEventView {
public:
    explicit ScriptRenderEventView(CK_RENDER_FLAGS flags = static_cast<CK_RENDER_FLAGS>(0));
    int GetFlags() const { return m_Flags; }

private:
    int m_Flags = 0;
};

class ScriptCheatEventView {
public:
    explicit ScriptCheatEventView(bool enabled = false);
    bool IsEnabled() const { return m_Enabled; }
    bool GetEnabled() const { return m_Enabled; }

private:
    bool m_Enabled = false;
};

class ScriptLoadObjectEventView {
public:
    ScriptLoadObjectEventView() = default;
    explicit ScriptLoadObjectEventView(const BML_LoadObjectEvent &event);
    ScriptLoadObjectEventView(const char *filename,
                              CKBOOL isMap,
                              const char *masterName,
                              CK_CLASSID filterClass,
                              CKBOOL addToScene,
                              CKBOOL reuseMeshes,
                              CKBOOL reuseMaterials,
                              CKBOOL dynamic,
                              CKContext *context,
                              XObjectArray *objectArray,
                              CKObject *masterObject);

    std::string GetFilename() const;
    bool IsMap() const { return m_IsMap; }
    std::string GetMasterName() const;
    int GetFilterClass() const { return m_FilterClass; }
    bool GetAddToScene() const { return m_AddToScene; }
    bool GetReuseMeshes() const { return m_ReuseMeshes; }
    bool GetReuseMaterials() const { return m_ReuseMaterials; }
    bool IsDynamic() const { return m_Dynamic; }
    int GetObjectCount() const;
    int GetObjectId(int index) const;
    CKObject *BorrowObject(int index) const;
    CKObject *BorrowMasterObject() const;

private:
    CKObject *ResolveObject(BML_ObjectRef reference, CK_CLASSID classId) const;

    std::string m_Filename;
    bool m_IsMap = false;
    std::string m_MasterName;
    int m_FilterClass = 0;
    bool m_AddToScene = false;
    bool m_ReuseMeshes = false;
    bool m_ReuseMaterials = false;
    bool m_Dynamic = false;

    std::vector<CK_ID> m_ObjectIds;
    std::vector<BML_ObjectRef> m_ObjectRefs;
    BML_ObjectRef m_MasterRef{};
    CK_ID m_MasterObjectId = 0;
};

class ScriptLoadScriptEventView {
public:
    ScriptLoadScriptEventView() = default;
    explicit ScriptLoadScriptEventView(const BML_LoadScriptEvent &event);
    ScriptLoadScriptEventView(CKContext *context, const char *filename, CKBehavior *script);
    std::string GetFilename() const;
    int GetScriptId() const { return m_ScriptId; }
    CKBehavior *BorrowScript() const;

private:

    std::string m_Filename;
    CK_ID m_ScriptId = 0;
    BML_ObjectRef m_ScriptRef{};
};

class ScriptCommandEventView {
public:
    ScriptCommandEventView() = default;
    explicit ScriptCommandEventView(const BML_CommandEvent &event);
    ScriptCommandEventView(ScriptCommandEventPhase phase, BML::CommandRecord *command,
                           const std::vector<std::string> *args);

    ScriptCommandEventPhase GetPhase() const { return m_Phase; }
    bool IsPre() const { return m_Phase == ScriptCommandEventPre; }
    bool IsPost() const { return m_Phase == ScriptCommandEventPost; }
    bool IsExecute() const { return m_Phase == ScriptCommandEventExecute; }
    bool IsComplete() const { return m_Phase == ScriptCommandEventComplete; }
    std::string GetCommandName() const;
    int GetArgCount() const;
    std::string GetArg(int index) const;
    std::string GetArgsText() const;
    std::string GetInvokedAs() const { return m_InvokedAs; }
    int ReadArgument(unsigned index, std::string &out) const;
    bool IsCheat() const;

private:
    ScriptCommandEventPhase m_Phase = ScriptCommandEventPre;
    std::string m_CommandName;
    std::string m_InvokedAs;
    std::vector<std::string> m_Args;
    bool m_IsCheat = false;
};

class ScriptConfigEventView {
public:
    ScriptConfigEventView() = default;
    ScriptConfigEventView(const BML_ConfigEvent &event,
                          std::weak_ptr<ScriptRuntimeScope> scope);
    ScriptConfigEventView(const char *modId, const char *category, const char *key,
                          Property *property);
    std::string GetModId() const;
    std::string GetCategory() const;
    std::string GetKey() const;
    int GetType() const { return m_Type; }
    bool HasProperty() const { return m_HasProperty; }
    BML_ConfigPropertyHandle PropertyHandle() const { return m_PropertyHandle; }
    const std::weak_ptr<ScriptRuntimeScope> &PropertyScope() const { return m_PropertyScope; }

private:
    std::string m_ModId;
    std::string m_Category;
    std::string m_Key;
    int m_Type = 0;
    bool m_HasProperty = false;
    BML_ConfigPropertyHandle m_PropertyHandle = 0;
    std::weak_ptr<ScriptRuntimeScope> m_PropertyScope;
};

class ScriptPhysicalizeEventView {
public:
    ScriptPhysicalizeEventView() = default;
    explicit ScriptPhysicalizeEventView(const BML_PhysicalizeEvent &event);
    ScriptPhysicalizeEventView(CKContext *context,
                               CK3dEntity *target,
                               CKBOOL fixed,
                               float friction,
                               float elasticity,
                               float mass,
                               const char *collGroup,
                               CKBOOL startFrozen,
                               CKBOOL enableColl,
                               CKBOOL calcMassCenter,
                               float linearDamp,
                               float rotDamp,
                               const char *collSurface,
                               VxVector massCenter,
                               int convexCnt,
                               CKMesh **convexMesh,
                               int ballCnt,
                               VxVector *ballCenter,
                               float *ballRadius,
                               int concaveCnt,
                               CKMesh **concaveMesh);

    int GetTargetId() const { return m_TargetId; }
    std::string GetTargetName() const;
    CK3dEntity *BorrowTarget() const;
    bool GetFixed() const { return m_Fixed; }
    float GetFriction() const { return m_Friction; }
    float GetElasticity() const { return m_Elasticity; }
    float GetMass() const { return m_Mass; }
    std::string GetCollisionGroup() const;
    bool GetStartFrozen() const { return m_StartFrozen; }
    bool GetEnableCollision() const { return m_EnableCollision; }
    bool GetAutoCalcMassCenter() const { return m_AutoCalcMassCenter; }
    float GetLinearDamp() const { return m_LinearDamp; }
    float GetRotDamp() const { return m_RotDamp; }
    std::string GetCollisionSurface() const;
    float GetMassCenterX() const { return m_MassCenter.x; }
    float GetMassCenterY() const { return m_MassCenter.y; }
    float GetMassCenterZ() const { return m_MassCenter.z; }
    BML_Vec3 GetMassCenter() const { return {m_MassCenter.x, m_MassCenter.y, m_MassCenter.z}; }
    bool HasCollisionGroup() const { return m_HasCollisionGroup; }
    bool HasCollisionSurface() const { return m_HasCollisionSurface; }
    BML_Vec3 GetSphereCenter(int index) const { auto v = GetBallCenter(index); return {v.x, v.y, v.z}; }
    int GetConvexCount() const { return m_ConvexCount; }
    CKMesh *BorrowConvexMesh(int index) const;
    int GetBallCount() const { return m_BallCount; }
    VxVector GetBallCenter(int index) const;
    float GetBallRadius(int index) const;
    float GetSphereRadius(int index) const { return GetBallRadius(index); }
    int GetConcaveCount() const { return m_ConcaveCount; }
    CKMesh *BorrowConcaveMesh(int index) const;

private:
    CKObject *ResolveObject(BML_ObjectRef reference, CK_CLASSID classId) const;


    CK_ID m_TargetId = 0;
    BML_ObjectRef m_TargetRef{};
    std::string m_TargetName;
    bool m_Fixed = false;
    float m_Friction = 0.0f;
    float m_Elasticity = 0.0f;
    float m_Mass = 0.0f;
    bool m_HasCollisionGroup = false, m_HasCollisionSurface = false;
    std::string m_CollisionGroup;
    bool m_StartFrozen = false;
    bool m_EnableCollision = false;
    bool m_AutoCalcMassCenter = false;
    float m_LinearDamp = 0.0f;
    float m_RotDamp = 0.0f;
    std::string m_CollisionSurface;
    VxVector m_MassCenter = VxVector(0, 0, 0);
    int m_ConvexCount = 0;
    std::vector<BML_ObjectRef> m_ConvexMeshRefs;
    int m_BallCount = 0;
    std::vector<VxVector> m_BallCenters;
    std::vector<float> m_BallRadii;
    int m_ConcaveCount = 0;
    std::vector<BML_ObjectRef> m_ConcaveMeshRefs;
};

class ScriptObjectEventView {
public:
    explicit ScriptObjectEventView(CKContext *context = nullptr, CK3dEntity *target = nullptr);
    explicit ScriptObjectEventView(const BML_ObjectEvent &event);
    int GetTargetId() const { return m_TargetId; }
    std::string GetTargetName() const;
    CK3dEntity *BorrowTarget() const;

private:

    CK_ID m_TargetId = 0;
    BML_ObjectRef m_TargetRef{};
    std::string m_TargetName;
};

class ScriptUiFrameView {
public:
    ScriptUiFrameView() = default;
    explicit ScriptUiFrameView(const BML_GUIEvent &event,
                               std::weak_ptr<ScriptRuntimeScope> scope = {}) noexcept;
    ~ScriptUiFrameView() noexcept { Invalidate(); }

    bool IsValid() const noexcept { return m_Active; }
    void Invalidate() noexcept {
        m_Active = false;
        if (m_LiveToken) {
            *m_LiveToken = false;
            m_LiveToken.reset();
        }
    }

    uint64_t GetFrameSequence() const noexcept { return m_Active ? m_FrameSequence : 0; }
    BML_Vec2 GetViewportPos() const noexcept {
        return m_Active ? m_ViewportPos : BML_Vec2{0.0f, 0.0f};
    }
    BML_Vec2 GetViewportSize() const noexcept {
        return m_Active ? m_ViewportSize : BML_Vec2{0.0f, 0.0f};
    }
    bool GetWantCaptureMouse() const noexcept { return m_Active && m_WantCaptureMouse; }
    bool GetWantCaptureKeyboard() const noexcept { return m_Active && m_WantCaptureKeyboard; }

    BML_UiFrame FrameHandle() const noexcept { return m_Active ? m_Frame : BML_UiFrame{0}; }
    const std::shared_ptr<bool> &LiveToken() const noexcept { return m_LiveToken; }
    const std::weak_ptr<ScriptRuntimeScope> &RuntimeScope() const noexcept { return m_Scope; }

private:
    bool m_Active = false;
    BML_UiFrame m_Frame = BML_UI_FRAME_INVALID;
    uint64_t m_FrameSequence = 0;
    BML_Vec2 m_ViewportPos{0.0f, 0.0f};
    BML_Vec2 m_ViewportSize{0.0f, 0.0f};
    bool m_WantCaptureMouse = false;
    bool m_WantCaptureKeyboard = false;
    std::shared_ptr<bool> m_LiveToken;
    std::weak_ptr<ScriptRuntimeScope> m_Scope;
};

} // namespace BML

#endif
