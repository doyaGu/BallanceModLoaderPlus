#include "BML/ExecuteBB.h"

#include "Loader/ModContext.h"
#include "BML/ILogger.h"
#include "UI/GameFontCatalog.h"
#include "Api/ExecuteBBAdapter.h"
#include "Behavior/World.h"

namespace {

BML::ExecuteBBAdapter *GetAdapter(const ModContextLease &context) {
    return context ? &context->ExecuteBB() : nullptr;
}

BML_ObjectRef Reference(ModContext &host, CKObject *object) {
    return object ? host.ObjectRefs().Issue(object) : BML_ObjectRef{};
}

BML_Vec3 Vector(const VxVector &v) {
    return {v.x, v.y, v.z};
}

void Run(ModContext &host, const char *operation, const BML::TypedBehavior<void> &behavior) {
    // Start runs immediately and lets the Loader finish a continuation without
    // requiring the 0.3.x caller to retain a task handle.
    auto task = BML::GraphRuntime::System(host.GetCKContext()).Start(behavior);
    const int rc = !task ? task.Code() : task->IsFinished() ? task->GetResult().Code() : BML_OK;
    if (rc && host.GetLogger())
        host.GetLogger()->Error("ExecuteBB::%s failed: error=%d", operation, rc);
}

BML::GameFont ToGameFont(ExecuteBB::FontType font) {
    const int value = static_cast<int>(font);
    return value >= static_cast<int>(ExecuteBB::NOFONT) &&
           value <= static_cast<int>(ExecuteBB::GAMEFONT_CREDITS_BIG)
        ? static_cast<BML::GameFont>(value)
        : BML::GameFont::None;
}

int ResolveFont(ExecuteBB::FontType font) {
    ModContextLease context;
    return context ? context->GetGameFonts().Resolve(ToGameFont(font)) : static_cast<int>(font);
}

BML::BB::PhysicsOptions MakePhysicalizeOptions(
    CKBOOL fixed, float friction, float elasticity, float mass,
    const char *collisionGroup, CKBOOL startFrozen, CKBOOL enableCollision,
    CKBOOL calculateMassCenter, float linearDamping, float rotationalDamping,
    const char *collisionSurface, VxVector massCenter) {
    BML::BB::PhysicsOptions definition;
    definition.Fixed = fixed;
    definition.Friction = friction;
    definition.Elasticity = elasticity;
    definition.Mass = mass;
    definition.CollisionGroup = collisionGroup ? collisionGroup : "";
    definition.StartFrozen = startFrozen;
    definition.EnableCollision = enableCollision;
    definition.CalculateMassCenter = calculateMassCenter;
    definition.LinearDamping = linearDamping;
    definition.RotationalDamping = rotationalDamping;
    definition.CollisionSurface = collisionSurface ? collisionSurface : "";
    definition.MassCenter = Vector(massCenter);
    return definition;
}

BML::BB::ImpulseOptions MakeForceOptions(
    ModContext &host, CK3dEntity *target, VxVector position, CK3dEntity *positionReference,
    VxVector direction, CK3dEntity *directionReference, float magnitude) {
    BML::BB::ImpulseOptions definition;
    definition.Target = Reference(host, target);
    definition.Position = Vector(position);
    definition.PositionReference = Reference(host, positionReference);
    definition.Direction = Vector(direction);
    definition.DirectionReference = Reference(host, directionReference);
    definition.Magnitude = magnitude;
    return definition;
}

BML::BB::LoadOptions MakeObjectLoadOptions(
    const char *file, const char *masterName, CK_CLASSID filter,
    CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic) {
    BML::BB::LoadOptions definition;
    definition.File = file ? file : "";
    definition.MasterName = masterName ? masterName : "";
    definition.FilterClass = filter;
    definition.AddToScene = addToScene;
    definition.ReuseMeshes = reuseMeshes;
    definition.ReuseMaterials = reuseMaterials;
    definition.Dynamic = dynamic;
    return definition;
}

} // namespace

namespace ExecuteBB {

void PhysicalizeConvex(CK3dEntity *target, CKBOOL fixed, float friction, float elasticity, float mass,
                       const char *collGroup, CKBOOL startFrozen, CKBOOL enableColl, CKBOOL calcMassCenter,
                       float linearDamp, float rotDamp, const char *collSurface, VxVector massCenter,
                       CKMesh *mesh) {
    ModContextLease context;
    if (!context)
        return;
    auto options = MakePhysicalizeOptions(
        fixed, friction, elasticity, mass, collGroup, startFrozen,
        enableColl, calcMassCenter, linearDamp, rotDamp, collSurface, massCenter);
    Run(*context, "PhysicalizeConvex", BML::BB::Physicalize(
        Reference(*context, target), BML::BB::Convex(Reference(*context, mesh)), options));
}

void PhysicalizeBall(CK3dEntity *target, CKBOOL fixed, float friction, float elasticity, float mass,
                     const char *collGroup, CKBOOL startFrozen, CKBOOL enableColl, CKBOOL calcMassCenter,
                     float linearDamp, float rotDamp, const char *collSurface, VxVector massCenter,
                     VxVector ballCenter, float ballRadius) {
    ModContextLease context;
    if (!context)
        return;
    auto options = MakePhysicalizeOptions(
        fixed, friction, elasticity, mass, collGroup, startFrozen,
        enableColl, calcMassCenter, linearDamp, rotDamp, collSurface, massCenter);
    options.Center = Vector(ballCenter);
    Run(*context, "PhysicalizeBall", BML::BB::Physicalize(
        Reference(*context, target), BML::BB::Sphere(ballRadius), options));
}

void PhysicalizeConcave(CK3dEntity *target, CKBOOL fixed, float friction, float elasticity, float mass,
                        const char *collGroup, CKBOOL startFrozen, CKBOOL enableColl, CKBOOL calcMassCenter,
                        float linearDamp, float rotDamp, const char *collSurface, VxVector massCenter,
                        CKMesh *mesh) {
    ModContextLease context;
    if (!context)
        return;
    auto options = MakePhysicalizeOptions(
        fixed, friction, elasticity, mass, collGroup, startFrozen,
        enableColl, calcMassCenter, linearDamp, rotDamp, collSurface, massCenter);
    Run(*context, "PhysicalizeConcave", BML::BB::Physicalize(
        Reference(*context, target), BML::BB::Concave(Reference(*context, mesh)), options));
}

void Unphysicalize(CK3dEntity *target) {
    ModContextLease context;
    if (context)
        Run(*context, "Unphysicalize", BML::BB::Unphysicalize(Reference(*context, target)));
}

void SetPhysicsForce(CK3dEntity *target, VxVector position, CK3dEntity *posRef,
                     VxVector direction, CK3dEntity *directionRef, float force) {
    ModContextLease context;
    if (context)
        Run(*context, "SetPhysicsForce", BML::BB::SetForce(Reference(*context, target),
            MakeForceOptions(*context, target, position, posRef, direction, directionRef, force)));
}

void UnsetPhysicsForce(CK3dEntity *target) {
    ModContextLease context;
    if (context)
        Run(*context, "UnsetPhysicsForce", BML::BB::ClearForce(Reference(*context, target)));
}

void PhysicsImpulse(CK3dEntity *target, VxVector position, CK3dEntity *posRef,
                    VxVector direction, CK3dEntity *dirRef, float impulse) {
    ModContextLease context;
    if (context)
        Run(*context, "PhysicsImpulse", BML::BB::PhysicsImpulse(
            MakeForceOptions(*context, target, position, posRef, direction, dirRef, impulse)));
}

void PhysicsWakeUp(CK3dEntity *target) {
    ModContextLease context;
    if (context)
        Run(*context, "PhysicsWakeUp", BML::BB::WakeUp(Reference(*context, target)));
}

std::pair<XObjectArray *, CKObject *> ObjectLoad(const char *file, bool rename, const char *mastername,
                                                  CK_CLASSID filter, CKBOOL addToScene, CKBOOL reuseMesh,
                                                  CKBOOL reuseMtl, CKBOOL dynamic) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter
        ? adapter->LoadObjects(MakeObjectLoadOptions(file, mastername, filter,
                                                    addToScene, reuseMesh, reuseMtl, dynamic),
                               rename)
        : std::make_pair(nullptr, nullptr);
}

CKBehavior *Create2DText(CKBehavior *script, CK2dEntity *target, FontType font, const char *text,
                         int align, VxRect margin, Vx2DVector offset, Vx2DVector pindent,
                         CKMaterial *bgmat, float caretsize, CKMaterial *caretmat, int flags) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateText(script, target, ResolveFont(font), text, align, margin,
                                         offset, pindent, bgmat, caretsize, caretmat, flags) : nullptr;
}

CKBehavior *CreatePhysicalizeConvex(CKBehavior *script, CK3dEntity *target, CKBOOL fixed,
                                    float friction, float elasticity, float mass, const char *collGroup,
                                    CKBOOL startFrozen, CKBOOL enableColl, CKBOOL calcMassCenter,
                                    float linearDamp, float rotDamp, const char *collSurface,
                                    VxVector massCenter, CKMesh *mesh) {
    ModContextLease context;
    if (!context)
        return nullptr;
    auto options = MakePhysicalizeOptions(
        fixed, friction, elasticity, mass, collGroup, startFrozen,
        enableColl, calcMassCenter, linearDamp, rotDamp, collSurface, massCenter);
    return context->ExecuteBB().CreatePhysicalize(
        script, target, BML::BB::Convex(Reference(*context, mesh)), options);
}

CKBehavior *CreatePhysicalizeBall(CKBehavior *script, CK3dEntity *target, CKBOOL fixed,
                                  float friction, float elasticity, float mass, const char *collGroup,
                                  CKBOOL startFrozen, CKBOOL enableColl, CKBOOL calcMassCenter,
                                  float linearDamp, float rotDamp, const char *collSurface,
                                  VxVector massCenter, VxVector ballCenter, float ballRadius) {
    ModContextLease context;
    if (!context)
        return nullptr;
    auto options = MakePhysicalizeOptions(
        fixed, friction, elasticity, mass, collGroup, startFrozen,
        enableColl, calcMassCenter, linearDamp, rotDamp, collSurface, massCenter);
    options.Center = Vector(ballCenter);
    return context->ExecuteBB().CreatePhysicalize(
        script, target, BML::BB::Sphere(ballRadius), options);
}

CKBehavior *CreatePhysicalizeConcave(CKBehavior *script, CK3dEntity *target, CKBOOL fixed,
                                     float friction, float elasticity, float mass, const char *collGroup,
                                     CKBOOL startFrozen, CKBOOL enableColl, CKBOOL calcMassCenter,
                                     float linearDamp, float rotDamp, const char *collSurface,
                                     VxVector massCenter, CKMesh *mesh) {
    ModContextLease context;
    if (!context)
        return nullptr;
    auto options = MakePhysicalizeOptions(
        fixed, friction, elasticity, mass, collGroup, startFrozen,
        enableColl, calcMassCenter, linearDamp, rotDamp, collSurface, massCenter);
    return context->ExecuteBB().CreatePhysicalize(
        script, target, BML::BB::Concave(Reference(*context, mesh)), options);
}

CKBehavior *CreateSetPhysicsForce(CKBehavior *script, CK3dEntity *target, VxVector position,
                                  CK3dEntity *posRef, VxVector direction,
                                  CK3dEntity *directionRef, float force) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateForce(script, target,
        MakeForceOptions(*context, target, position, posRef, direction, directionRef, force), false) : nullptr;
}

CKBehavior *CreatePhysicsImpulse(CKBehavior *script, CK3dEntity *target, VxVector position,
                                 CK3dEntity *posRef, VxVector direction, CK3dEntity *dirRef,
                                 float impulse) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateForce(script, target,
        MakeForceOptions(*context, target, position, posRef, direction, dirRef, impulse), true) : nullptr;
}

CKBehavior *CreatePhysicsWakeUp(CKBehavior *script, CK3dEntity *target) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateWakeUp(script, target) : nullptr;
}

CKBehavior *CreateObjectLoad(CKBehavior *script, const char *file, const char *mastername,
                             CK_CLASSID filter, CKBOOL addToScene, CKBOOL reuseMesh,
                             CKBOOL reuseMtl, CKBOOL dynamic) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateObjectLoad(script, MakeObjectLoadOptions(
        file, mastername, filter, addToScene, reuseMesh, reuseMtl, dynamic)) : nullptr;
}

CKBehavior *CreateSendMessage(CKBehavior *script, const char *msg, CKBeObject *dest) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateSend(script, msg, dest) : nullptr;
}

CKBehavior *CreateHookBlock(CKBehavior *script, CKBehaviorCallback callback, void *arg,
                            int inCount, int outCount) {
    ModContextLease context;
    auto *adapter = GetAdapter(context);
    return adapter ? adapter->CreateHook(script, callback, arg, inCount, outCount) : nullptr;
}

} // namespace ExecuteBB
