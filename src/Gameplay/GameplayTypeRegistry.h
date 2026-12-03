#ifndef BML_GAMEPLAY_TYPE_REGISTRY_H
#define BML_GAMEPLAY_TYPE_REGISTRY_H

#include <string>
#include <vector>

#include "BML/Behavior.hpp"
#include "CKAll.h"
#include "Logging/Logger.h"

class ModContext;

namespace BML {

struct GameplayTypeRegistration {
    std::string Owner;
    bool Applied = false;
};

struct BallTypeInfo : GameplayTypeRegistration {
    std::string File;
    std::string Id;
    std::string Name;
    std::string ObjName;

    CKGroup *AllGroup = nullptr;
    CK3dObject *BallObj = nullptr;

    CKGroup *PiecesGroup = nullptr;
    CK3dEntity *PiecesFrame = nullptr;

    CKBehavior *Explosion = nullptr;
    CKBehavior *Reset = nullptr;

    std::string CollGroup;

    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
    float Force = 0.0f;
    float Radius = 0.0f;
};

struct FloorTypeInfo : GameplayTypeRegistration {
    std::string Name;
    std::string CollGroup;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    CKBOOL EnableColl = FALSE;
};

struct ModulConvexInfo : FloorTypeInfo {
    CKBOOL Fixed = FALSE;
    CKBOOL Frozen = FALSE;
    CKBOOL MassCenter = FALSE;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
};

struct ModulBallInfo : ModulConvexInfo {
    float Radius = 0.0f;
};

struct ModulInfo : GameplayTypeRegistration {
    std::string Name;
    int Type = 0;
};

// Host service backing ctx.Gameplay().Register* definitions and injecting them
// into Virtools base entities and behavior graphs on game load.
class GameplayTypeRegistry final {
public:
    explicit GameplayTypeRegistry(ModContext &context) noexcept;

    bool Start();
    bool Stop();
    void OnLoadObject(const char *filename, XObjectArray *objArray);
    void OnLoadScript(CKBehavior *script);
    void OnProcess();
    void OnExitGame();

    void CleanupOwner(const std::string &owner);
    void RegisterBallType(const std::string &owner, const char *ballFile, const char *ballId,
                          const char *ballName, const char *objName, float friction,
                          float elasticity, float mass, const char *collGroup, float linearDamp,
                          float rotDamp, float force, float radius);
    void RegisterFloorType(const std::string &owner, const char *floorName, float friction,
                           float elasticity, float mass, const char *collGroup, bool enableColl);
    void RegisterModulBall(const std::string &owner, const char *modulName, bool fixed,
                           float friction, float elasticity, float mass, const char *collGroup,
                           bool frozen, bool enableColl, bool calcMassCenter, float linearDamp,
                           float rotDamp, float radius);
    void RegisterModulConvex(const std::string &owner, const char *modulName, bool fixed,
                             float friction, float elasticity, float mass, const char *collGroup,
                             bool frozen, bool enableColl, bool calcMassCenter, float linearDamp,
                             float rotDamp);
    void RegisterTrafo(const std::string &owner, const char *modulName);
    void RegisterModul(const std::string &owner, const char *modulName);

private:
    void OnLoadBalls();
    void OnLoadLevelinit();
    void OnLoadSounds();
    void InstallBallBehaviorPatch();
    bool CloseBallBehaviorPatch(const char *operation);

    ModContext &m_Context;
    Logger m_Logger{"GameplayTypes"};
    bool m_Started = false;

    CKDataArray *m_PhysicsBall = nullptr;
    CKGroup *m_AllBalls = nullptr;

    Behavior::Session m_Behavior;
    Behavior::Patch m_BallPatch;
    Behavior::ObjectRef m_GameplayScript{};
    Behavior::ObjectRef m_EventHandler{};
    bool m_BallPatchPending = false;

    std::vector<BallTypeInfo> m_BallTypes;
    std::vector<FloorTypeInfo> m_FloorTypes;
    std::vector<ModulInfo> m_Moduls;
    std::vector<ModulConvexInfo> m_ModulConvexes;
    std::vector<ModulBallInfo> m_ModulBalls;
};

} // namespace BML

#endif // BML_GAMEPLAY_TYPE_REGISTRY_H
