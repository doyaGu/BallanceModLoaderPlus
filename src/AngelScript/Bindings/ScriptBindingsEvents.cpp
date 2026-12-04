#include "AngelScript/Bindings/ScriptBindingsEvents.h"

#include <memory>
#include <new>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptCallbackEvents.h"
#include "AngelScript/ScriptEventService.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"

namespace BML {
namespace {

using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;

} // namespace

class ScriptEventsView final : public ScriptView {
public:
    using ScriptView::ScriptView;

    int OnWithHandle(int event, asIScriptFunction *callback, ScriptEventHandle *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        return access.Owner().EventsForAuthoring().On(static_cast<ScriptGameEvent>(event),
                                                      callback, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int OnNoHandle(int event, asIScriptFunction *callback) const {
        ScriptEventHandle *out = nullptr;
        const int code = OnWithHandle(event, callback, out);
        if (out)
            out->Release();
        return code;
    }
    int OnAnyGameEventWithHandle(asIScriptFunction *callback, ScriptEventHandle *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        return access.Owner().EventsForAuthoring().OnAnyGameEvent(callback, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int OnAnyGameEventNoHandle(asIScriptFunction *callback) const {
        ScriptEventHandle *out = nullptr;
        const int code = OnAnyGameEventWithHandle(callback, out);
        if (out)
            out->Release();
        return code;
    }

#define BML_AS_EVENT_FORWARD(Name, ServiceMethod)                                                  \
    int Name##WithHandle(asIScriptFunction *callback, ScriptEventHandle *&out) const try {         \
        out = nullptr;                                                                             \
        ScriptRuntimeAccess access(Ticket);                                                        \
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)            \
            return admission;                                                                      \
        return access.Owner().EventsForAuthoring().ServiceMethod(callback, out);                   \
    } catch (const std::bad_alloc &) {                                                             \
        return BML_ERROR_OUT_OF_MEMORY;                                                            \
    } catch (...) {                                                                                \
        return BML_ERROR_FAIL;                                                                     \
    }                                                                                              \
    int Name##NoHandle(asIScriptFunction *callback) const {                                        \
        ScriptEventHandle *out = nullptr;                                                          \
        const int code = Name##WithHandle(callback, out);                                          \
        if (out)                                                                                   \
            out->Release();                                                                        \
        return code;                                                                               \
    }

    BML_AS_EVENT_FORWARD(OnCheatChanged, OnCheatChanged)
    BML_AS_EVENT_FORWARD(OnLoadObject, OnLoadObject)
    BML_AS_EVENT_FORWARD(OnLoadScript, OnLoadScript)
    BML_AS_EVENT_FORWARD(OnCommand, OnCommand)
    BML_AS_EVENT_FORWARD(OnPreCommand, OnPreCommand)
    BML_AS_EVENT_FORWARD(OnPostCommand, OnPostCommand)
    BML_AS_EVENT_FORWARD(OnConfigChanged, OnConfigChanged)
    BML_AS_EVENT_FORWARD(OnPhysicalize, OnPhysicalize)
    BML_AS_EVENT_FORWARD(OnUnphysicalize, OnUnphysicalize)
    BML_AS_EVENT_FORWARD(OnGUI, OnGUI)
#undef BML_AS_EVENT_FORWARD

    template <ScriptGameEvent Event>
    int OnFixedWithHandle(asIScriptFunction *callback, ScriptEventHandle *&out) const {
        return OnWithHandle(static_cast<int>(Event), callback, out);
    }
    template <ScriptGameEvent Event>
    int OnFixedNoHandle(asIScriptFunction *callback) const {
        return OnNoHandle(static_cast<int>(Event), callback);
    }
};

ScriptEventsView *AttachScriptEventsView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Events);
}

int RegisterScriptEventsTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueType<ScriptRenderEventView>(reg, "RenderEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptCheatEventView>(reg, "CheatEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptLoadObjectEventView>(reg, "LoadObjectEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptLoadScriptEventView>(reg, "LoadScriptEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptCommandEventView>(reg, "CommandEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptConfigEventView>(reg, "ConfigEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptPhysicalizeEventView>(reg, "PhysicalizeEvent") < 0)
        return asERROR;
    if (RegisterValueType<ScriptObjectEventView>(reg, "ObjectEvent") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg, engine->RegisterObjectType("EventHandle", 0, asOBJ_REF), "class EventHandle");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Events", 0, asOBJ_REF), "class Events");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript event types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript event types.", asERROR);
}

int RegisterScriptEventsFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("void EventCallback(const BML::Context &in)"),
                   "funcdef EventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void AnyGameEventCallback(const BML::Context &in, BML::GameEvent)"),
                   "funcdef AnyGameEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void CheatEventCallback(const BML::Context &in, const BML::CheatEvent &in)"),
                   "funcdef CheatEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void LoadObjectEventCallback(const BML::Context &in, const BML::LoadObjectEvent &in)"),
                   "funcdef LoadObjectEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void LoadScriptEventCallback(const BML::Context &in, const BML::LoadScriptEvent &in)"),
                   "funcdef LoadScriptEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void CommandEventCallback(const BML::Context &in, const BML::CommandEvent &in)"),
                   "funcdef CommandEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void ConfigEventCallback(const BML::Context &in, const BML::ConfigEvent &in)"),
                   "funcdef ConfigEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void PhysicalizeEventCallback(const BML::Context &in, const BML::PhysicalizeEvent &in)"),
                   "funcdef PhysicalizeEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void ObjectEventCallback(const BML::Context &in, const BML::ObjectEvent &in)"),
                   "funcdef ObjectEventCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void GUICallback(const BML::Context &in, BML::UiFrame &inout)"),
                   "funcdef GUICallback");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript event funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript event funcdefs.", asERROR);
}

int RegisterScriptEventsMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueMethods<ScriptRenderEventView>(reg, "RenderEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptCheatEventView>(reg, "CheatEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptLoadObjectEventView>(reg, "LoadObjectEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptLoadScriptEventView>(reg, "LoadScriptEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptCommandEventView>(reg, "CommandEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptConfigEventView>(reg, "ConfigEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptPhysicalizeEventView>(reg, "PhysicalizeEvent") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptObjectEventView>(reg, "ObjectEvent") < 0)
        return asERROR;

    if (RegisterRefMethods<ScriptEventHandle>(reg, "EventHandle") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptEventsView>(reg, "Events") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("EventHandle", "bool IsValid() const",
                                                asMETHOD(ScriptEventHandle, IsValid),
                                                asCALL_THISCALL),
                   "EventHandle::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("EventHandle", "int Cancel()",
                                                asMETHOD(ScriptEventHandle, Cancel),
                                                asCALL_THISCALL),
                   "EventHandle::Cancel");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("RenderEvent", "int get_Flags() const",
                                                asMETHOD(ScriptRenderEventView, GetFlags),
                                                asCALL_THISCALL),
                   "RenderEvent::Flags");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CheatEvent", "bool get_Enabled() const",
                                                asMETHOD(ScriptCheatEventView, GetEnabled),
                                                asCALL_THISCALL),
                   "CheatEvent::Enabled");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "string get_Filename() const",
                                                BML_AS_GENERIC_METHOD(&ScriptLoadObjectEventView::GetFilename),
                                                asCALL_GENERIC),
                   "LoadObjectEvent::Filename");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "bool get_IsMap() const",
                                                asMETHOD(ScriptLoadObjectEventView, IsMap),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::IsMap");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "string get_MasterName() const",
                                                BML_AS_GENERIC_METHOD(&ScriptLoadObjectEventView::GetMasterName),
                                                asCALL_GENERIC),
                   "LoadObjectEvent::MasterName");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "int get_FilterClass() const",
                                                asMETHOD(ScriptLoadObjectEventView, GetFilterClass),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::FilterClass");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "bool get_AddToScene() const",
                                                asMETHOD(ScriptLoadObjectEventView, GetAddToScene),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::AddToScene");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "bool get_ReuseMeshes() const",
                                                asMETHOD(ScriptLoadObjectEventView, GetReuseMeshes),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::ReuseMeshes");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "bool get_ReuseMaterials() const",
                                                asMETHOD(ScriptLoadObjectEventView, GetReuseMaterials),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::ReuseMaterials");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "bool get_Dynamic() const",
                                                asMETHOD(ScriptLoadObjectEventView, IsDynamic),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::Dynamic");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "int get_ObjectCount() const",
                                                asMETHOD(ScriptLoadObjectEventView, GetObjectCount),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::ObjectCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "int GetObjectId(int index) const",
                                                asMETHOD(ScriptLoadObjectEventView, GetObjectId),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::GetObjectId");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "CKObject@ BorrowObject(int index) const",
                                                asMETHOD(ScriptLoadObjectEventView, BorrowObject),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::BorrowObject");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadObjectEvent", "CKObject@ BorrowMasterObject() const",
                                                asMETHOD(ScriptLoadObjectEventView, BorrowMasterObject),
                                                asCALL_THISCALL),
                   "LoadObjectEvent::BorrowMasterObject");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadScriptEvent", "string get_Filename() const",
                                                BML_AS_GENERIC_METHOD(&ScriptLoadScriptEventView::GetFilename),
                                                asCALL_GENERIC),
                   "LoadScriptEvent::Filename");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadScriptEvent", "int get_ScriptId() const",
                                                asMETHOD(ScriptLoadScriptEventView, GetScriptId),
                                                asCALL_THISCALL),
                   "LoadScriptEvent::ScriptId");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("LoadScriptEvent", "CKBehavior@ BorrowScript() const",
                                                asMETHOD(ScriptLoadScriptEventView, BorrowScript),
                                                asCALL_THISCALL),
                   "LoadScriptEvent::BorrowScript");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "CommandEventPhase get_Phase() const",
                                                asMETHOD(ScriptCommandEventView, GetPhase),
                                                asCALL_THISCALL),
                   "CommandEvent::Phase");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "bool get_IsPre() const",
                                                asMETHOD(ScriptCommandEventView, IsPre),
                                                asCALL_THISCALL),
                   "CommandEvent::IsPre");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "bool get_IsPost() const",
                                                asMETHOD(ScriptCommandEventView, IsPost),
                                                asCALL_THISCALL),
                   "CommandEvent::IsPost");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "bool get_IsExecute() const",
                                                asMETHOD(ScriptCommandEventView, IsExecute),
                                                asCALL_THISCALL),
                   "CommandEvent::IsExecute");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "bool get_IsComplete() const",
                                                asMETHOD(ScriptCommandEventView, IsComplete),
                                                asCALL_THISCALL),
                   "CommandEvent::IsComplete");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "string get_Name() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandEventView::GetCommandName),
                                                asCALL_GENERIC),
                   "CommandEvent::Name");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "string get_InvokedAs() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandEventView::GetInvokedAs),
                                                asCALL_GENERIC),
                   "CommandEvent::InvokedAs");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "int get_ArgumentCount() const",
                                                asMETHOD(ScriptCommandEventView, GetArgCount),
                                                asCALL_THISCALL),
                   "CommandEvent::ArgumentCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent",
                                                "int ReadArgument(uint index, string &out argument) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandEventView::ReadArgument),
                                                asCALL_GENERIC),
                   "CommandEvent::ReadArgument");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandEvent", "bool get_Cheat() const",
                                                asMETHOD(ScriptCommandEventView, IsCheat),
                                                asCALL_THISCALL),
                   "CommandEvent::Cheat");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigEvent", "string get_ModId() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigEventView::GetModId),
                                                asCALL_GENERIC),
                   "ConfigEvent::ModId");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigEvent", "string get_Category() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigEventView::GetCategory),
                                                asCALL_GENERIC),
                   "ConfigEvent::Category");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigEvent", "string get_Key() const",
                                                BML_AS_GENERIC_METHOD(&ScriptConfigEventView::GetKey),
                                                asCALL_GENERIC),
                   "ConfigEvent::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigEvent", "ConfigPropertyType get_Type() const",
                                                asMETHOD(ScriptConfigEventView, GetType),
                                                asCALL_THISCALL),
                   "ConfigEvent::Type");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ConfigEvent", "bool get_HasProperty() const",
                                                asMETHOD(ScriptConfigEventView, HasProperty),
                                                asCALL_THISCALL),
                   "ConfigEvent::HasProperty");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "bool get_HasCollisionGroup() const",
                                                asMETHOD(ScriptPhysicalizeEventView, HasCollisionGroup),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::HasCollisionGroup");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "bool get_HasCollisionSurface() const",
                                                asMETHOD(ScriptPhysicalizeEventView, HasCollisionSurface),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::HasCollisionSurface");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "int get_TargetId() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetTargetId),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::TargetId");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "string get_TargetName() const",
                                                BML_AS_GENERIC_METHOD(&ScriptPhysicalizeEventView::GetTargetName),
                                                asCALL_GENERIC),
                   "PhysicalizeEvent::TargetName");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "CK3dEntity@ BorrowTarget() const",
                                                asMETHOD(ScriptPhysicalizeEventView, BorrowTarget),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::BorrowTarget");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "bool get_Fixed() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetFixed),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::Fixed");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "float get_Friction() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetFriction),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::Friction");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "float get_Elasticity() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetElasticity),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::Elasticity");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "float get_Mass() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetMass),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::Mass");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "string get_CollisionGroup() const",
                                                BML_AS_GENERIC_METHOD(&ScriptPhysicalizeEventView::GetCollisionGroup),
                                                asCALL_GENERIC),
                   "PhysicalizeEvent::CollisionGroup");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "bool get_StartFrozen() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetStartFrozen),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::StartFrozen");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "bool get_EnableCollision() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetEnableCollision),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::EnableCollision");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "bool get_CalcMassCenter() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetAutoCalcMassCenter),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::CalcMassCenter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "float get_LinearDamp() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetLinearDamp),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::LinearDamp");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "float get_RotDamp() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetRotDamp),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::RotDamp");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "string get_CollisionSurface() const",
                                                BML_AS_GENERIC_METHOD(&ScriptPhysicalizeEventView::GetCollisionSurface),
                                                asCALL_GENERIC),
                   "PhysicalizeEvent::CollisionSurface");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "BML::Vec3 get_MassCenter() const",
                                                BML_AS_GENERIC_METHOD(&ScriptPhysicalizeEventView::GetMassCenter),
                                                asCALL_GENERIC),
                   "PhysicalizeEvent::MassCenter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "int get_ConvexCount() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetConvexCount),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::ConvexCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "CKMesh@ BorrowConvexMesh(int index) const",
                                                asMETHOD(ScriptPhysicalizeEventView, BorrowConvexMesh),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::BorrowConvexMesh");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "int get_SphereCount() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetBallCount),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::SphereCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "BML::Vec3 GetSphereCenter(int index) const",
                                                BML_AS_GENERIC_METHOD(&ScriptPhysicalizeEventView::GetSphereCenter),
                                                asCALL_GENERIC),
                   "PhysicalizeEvent::GetSphereCenter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "float GetSphereRadius(int index) const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetSphereRadius),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::GetSphereRadius");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "int get_ConcaveCount() const",
                                                asMETHOD(ScriptPhysicalizeEventView, GetConcaveCount),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::ConcaveCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("PhysicalizeEvent", "CKMesh@ BorrowConcaveMesh(int index) const",
                                                asMETHOD(ScriptPhysicalizeEventView, BorrowConcaveMesh),
                                                asCALL_THISCALL),
                   "PhysicalizeEvent::BorrowConcaveMesh");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ObjectEvent", "int get_TargetId() const",
                                                asMETHOD(ScriptObjectEventView, GetTargetId),
                                                asCALL_THISCALL),
                   "ObjectEvent::TargetId");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ObjectEvent", "string get_TargetName() const",
                                                BML_AS_GENERIC_METHOD(&ScriptObjectEventView::GetTargetName),
                                                asCALL_GENERIC),
                   "ObjectEvent::TargetName");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("ObjectEvent", "CK3dEntity@ BorrowTarget() const",
                                                asMETHOD(ScriptObjectEventView, BorrowTarget),
                                                asCALL_THISCALL),
                   "ObjectEvent::BorrowTarget");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Events", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptEventsView::IsValid),
                                                asCALL_GENERIC),
                   "Events::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Events", "int On(GameEvent event, EventCallback@+ callback) const",
                                                BML_AS_GENERIC_METHOD(&ScriptEventsView::OnNoHandle),
                                                asCALL_GENERIC),
                   "Events::On");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Events", "int On(GameEvent event, EventCallback@+ callback, EventHandle@ &out handle) const",
                       BML_AS_GENERIC_METHOD(&ScriptEventsView::OnWithHandle), asCALL_GENERIC),
                   "Events::On(handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Events", "int OnAnyGameEvent(AnyGameEventCallback@+ callback) const",
                                                BML_AS_GENERIC_METHOD(&ScriptEventsView::OnAnyGameEventNoHandle),
                                                asCALL_GENERIC),
                   "Events::OnAnyGameEvent");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Events",
                       "int OnAnyGameEvent(AnyGameEventCallback@+ callback, EventHandle@ &out handle) const",
                       BML_AS_GENERIC_METHOD(&ScriptEventsView::OnAnyGameEventWithHandle),
                       asCALL_GENERIC),
                   "Events::OnAnyGameEvent(handle)");

#define BML_AS_REGISTER_EVENT_PAIR(MethodName, FuncdefType, CppBase)                               \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("Events",                                     \
                   "int " MethodName "(" FuncdefType "@+ callback) const",                         \
                   BML_AS_GENERIC_METHOD(&ScriptEventsView::CppBase##NoHandle), asCALL_GENERIC),   \
                   "Events::" MethodName);                                                         \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("Events",                                     \
                   "int " MethodName "(" FuncdefType "@+ callback, EventHandle@ &out handle) const", \
                   BML_AS_GENERIC_METHOD(&ScriptEventsView::CppBase##WithHandle), asCALL_GENERIC), \
                   "Events::" MethodName "(handle)")

    BML_AS_REGISTER_EVENT_PAIR("OnCheatChanged", "CheatEventCallback", OnCheatChanged);
    BML_AS_REGISTER_EVENT_PAIR("OnLoadObject", "LoadObjectEventCallback", OnLoadObject);
    BML_AS_REGISTER_EVENT_PAIR("OnLoadScript", "LoadScriptEventCallback", OnLoadScript);
    BML_AS_REGISTER_EVENT_PAIR("OnCommand", "CommandEventCallback", OnCommand);
    BML_AS_REGISTER_EVENT_PAIR("OnPreCommand", "CommandEventCallback", OnPreCommand);
    BML_AS_REGISTER_EVENT_PAIR("OnPostCommand", "CommandEventCallback", OnPostCommand);
    BML_AS_REGISTER_EVENT_PAIR("OnConfigChanged", "ConfigEventCallback", OnConfigChanged);
    BML_AS_REGISTER_EVENT_PAIR("OnPhysicalize", "PhysicalizeEventCallback", OnPhysicalize);
    BML_AS_REGISTER_EVENT_PAIR("OnUnphysicalize", "ObjectEventCallback", OnUnphysicalize);
    BML_AS_REGISTER_EVENT_PAIR("OnGUI", "GUICallback", OnGUI);
    BML_AS_REGISTER_EVENT_PAIR("OnGUI", "EventCallback", OnGUI);
#undef BML_AS_REGISTER_EVENT_PAIR

#define BML_AS_REGISTER_GAME_EVENT_SHORTCUT(EventSuffix)                                           \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("Events",                                     \
                   "int On" #EventSuffix "(EventCallback@+ callback) const",                       \
                   BML_AS_GENERIC_METHOD(&ScriptEventsView::OnFixedNoHandle<ScriptGameEvent##EventSuffix>), \
                   asCALL_GENERIC), "Events::On" #EventSuffix);                                    \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("Events",                                     \
                   "int On" #EventSuffix "(EventCallback@+ callback, EventHandle@ &out handle) const", \
                   BML_AS_GENERIC_METHOD(&ScriptEventsView::OnFixedWithHandle<ScriptGameEvent##EventSuffix>), \
                   asCALL_GENERIC), "Events::On" #EventSuffix "(handle)")

    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreStartMenu);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostStartMenu);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(ExitGame);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreLoadLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostLoadLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(StartLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreResetLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostResetLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PauseLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(UnpauseLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreExitLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostExitLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreNextLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostNextLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(Dead);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreEndLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostEndLevel);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CounterActive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CounterInactive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(BallNavActive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(BallNavInactive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CamNavActive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(CamNavInactive);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(BallOff);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreCheckpointReached);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostCheckpointReached);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(LevelFinish);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(GameOver);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(ExtraPoint);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreSubLife);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostSubLife);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PreLifeUp);
    BML_AS_REGISTER_GAME_EVENT_SHORTCUT(PostLifeUp);
#undef BML_AS_REGISTER_GAME_EVENT_SHORTCUT
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript event members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript event members.", asERROR);
}

} // namespace BML
