#include "Mods/NewBallTypeMod.h"

#include "Behavior/World.h"
#include "BML/BB/Objects.hpp"
#include "BML/Guids/Logics.h"
#include "BML/Guids/Narratives.h"
#include "BML/Guids/physics_RT.h"
#include "BML/IBML.h"
#include "Gameplay/ScriptTarget.h"
#include "Loader/ModContext.h"
#include "StringUtils.h"

#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

using namespace BML;
namespace {

using Balls = std::vector<BallTypeInfo>;
using Edits = std::vector<Edit>;
using GameScript::Child;

Port AddCase(Edit &edit, const NodeView &node, const std::string &value) {
    edit.Set(edit.AppendPin(node, "Pin", BML_BehaviorStringType()), value);
    return edit.AppendOut(node, "Out");
}

bool AddPhysicalize(Edits &edits, const GraphSnapshot &graph, const Balls &balls) {
    auto physicalize = graph.FindFirst("Physicalize").ValueOr({});
    auto switchOnBall = graph.FindFirst("Switch On Parameter").ValueOr({});
    auto show = graph.FindFirst("Show").ValueOr({});
    auto source = graph.Next(graph.In(0), "Op").ValueOr({});
    if (!physicalize.IsValid() || !switchOnBall.IsValid() || !show.IsValid())
        return false;
    auto &edit = edits.emplace_back(graph.Edit());
    for (const auto &ball : balls) {
        auto route = AddCase(edit, switchOnBall, ball.m_ObjName);
        bool sphere = ball.m_Radius > 0.0f;
        auto added = edit.Add(Block(GameScript::Type(PHYSICS_RT_PHYSICALIZE))
                                  .Setting(0, sphere ? 0 : 1)
                                  .Setting(1, sphere ? 1 : 0)
                                  .Setting(2, 0)
                                  .Setting(3, BML_Vec3{}));
        edit.ShareTo(physicalize.Target(), added.Target());
        for (int pin = 0; pin < 11; ++pin)
            edit.ShareTo(physicalize.Pin(pin), added.Pin(pin));
        if (sphere) {
            edit.Set(added.Pin(11), BML_Vec3{});
            edit.Set(added.Pin(12), ball.m_Radius);
        } else {
            edit.BindTo(source.Pout(0), added.Pin(11));
        }
        edit.Flow(route, added.In(0));
        edit.Flow(added.Out(0), show.In(0));
    }
    return true;
}

bool ExtendResetBallPieces(Edits &edits, const GraphSnapshot &graph, const Balls &balls) {
    auto sequencer = graph.FindFirst("Sequencer").ValueOr({});
    auto scripts = graph.FindFirst("Parameter Selector").ValueOr({});
    auto tail = sequencer.Out(4);
    auto exit = graph.NextLink(tail);
    if (!exit || graph.Next(tail) || !scripts.IsValid())
        return false;
    auto &edit = edits.emplace_back(graph.Edit());
    Port previous;
    for (const auto &ball : balls) {
        edit.Set(edit.AppendPin(scripts, "Pin", BML_BehaviorStringType()),
                 "Ball_ResetPieces_" + ball.m_Name);
        // Each existing piece selector returns to the sequencer for the next piece.
        auto input = edit.AppendIn(scripts, "In");
        if (previous.IsValid())
            edit.Flow(previous, input, 0, FlowMode::AllowCycle);
        else
            edit.Flow(tail, input, 0, FlowMode::AllowCycle);
        previous = edit.AppendOut(sequencer, "Out");
    }
    edit.Reconnect(*exit, previous, graph.Out(0));
    return true;
}

// Each original edge has a single redirect, regardless of ball count.
bool AddAttributes(Edits &edits, const GraphSnapshot &graph, const Balls &balls,
                   CKAttributeType trafoType = -1) {
    const bool remove = trafoType < 0;
    auto original = graph.FindFirst("Remove Attribute").ValueOr({});
    auto edge = remove ? graph.NextLink(graph.In(0)) : graph.PreviousLink(graph.Out(0));
    if (!edge || (remove && !original.IsValid()))
        return false;
    auto &edit = edits.emplace_back(graph.Edit());
    Port previous;
    for (const auto &ball : balls) {
        auto prototype = remove ? VT_LOGICS_REMOVEATTRIBUTE : VT_LOGICS_SETATTRIBUTE;
        auto added = edit.Add(Block(GameScript::Type(prototype)).Target(ball.m_BallObj));
        if (remove) {
            edit.ShareTo(original.Pin(0), added.Pin(0));
        } else {
            edit.Set(added.Pin(0), Value::As(BML_BehaviorAttributeType(), int32_t(trafoType)));
            edit.Set(edit.AppendPin(added, "Attribute Value", BML_BehaviorStringType()), ball.m_ID);
        }
        if (previous.IsValid())
            edit.Flow(previous, added.In(0));
        else
            edit.Reconnect(*edge, edge->From(), added.In(0));
        previous = added.Out(0);
    }
    edit.Flow(previous, edge->To());
    return true;
}

const char *BuildEventHandlerEdit(Edits &edits, const GraphSnapshot &root, const Balls &balls) {
    auto reset = Child(root, "reset Level");
    if (!ExtendResetBallPieces(edits, Child(reset, "reset Ballpieces"), balls))
        return "reset Level/reset Ballpieces";
    if (!AddAttributes(edits, Child(Child(reset, "reset  Level"), "reset Level"), balls))
        return "reset Level/Remove Attribute";
    auto exit = Child(root, "Exit Level");
    if (!ExtendResetBallPieces(edits, Child(exit, "reset Ballpieces"), balls))
        return "Exit Level/reset Ballpieces";
    if (!AddAttributes(edits, Child(exit, "reset Level"), balls))
        return "Exit Level/Remove Attribute";
    return nullptr;
}

// The pieces and fadeout graphs share one new flag per ball in their parent.
// Their new input/output parameters and the typed Identity prototypes must be
// connected during installation, before the same Patch is published.
int InstallPieceFlags(uint64_t key, CKBehavior *pieceSwitch, CKBehavior *currentUsed,
                      const Balls &balls) {
    const auto *api = GraphRuntime::Api();
    auto *pieces = pieceSwitch ? pieceSwitch->GetParent() : nullptr;
    auto *fadeout = currentUsed ? currentUsed->GetParent() : nullptr;
    auto *trafo = pieces ? pieces->GetParent() : nullptr;
    if (!trafo || !fadeout || fadeout->GetParent() != trafo || !pieces->GetOutputCount() ||
        !currentUsed->GetOutputCount() || !currentUsed->GetOutputParameterCount())
        return BML_ERROR_OBJECT_INVALID;
    auto identity = [&](CKBehavior *graph, CKBOOL value) -> CKBehavior * {
        auto *node = api->Create(key, graph, VT_LOGICS_IDENTITY);
        if (!node || !node->GetInputParameterCount() || !node->GetOutputParameterCount())
            return nullptr;
        auto *pin = node->GetInputParameter(0);
        pin->SetGUID(CKPGUID_BOOL);
        node->GetOutputParameter(0)->SetGUID(CKPGUID_BOOL);
        if (api->Assign(key, pin, {CKPGUID_BOOL, &value, sizeof value}))
            return nullptr;
        return node;
    };
    auto link = [&](CKBehavior *from, int out, CKBehavior *to, int in = 0, int delay = 0) {
        return out < from->GetOutputCount() && in < to->GetInputCount() &&
               api->Link(key, from->GetOutput(out), to->GetInput(in), delay,
                         delay ? Flow::AllowCycle : Flow::Normal);
    };
    for (const auto &ball : balls) {
        const auto usedName = "__BML_NewBall_Used_" + ball.m_ID;
        const auto *name = usedName.c_str();
        auto *used = static_cast<CKParameterLocal *>(api->AppendParameter(key, trafo, name, CKPGUID_BOOL, 0));
        auto *pieceResult = static_cast<CKParameterOut *>(api->AppendParameter(key, pieces, name, CKPGUID_BOOL, 2));
        auto *caseId = api->AppendParameter(key, pieceSwitch, "Pin", CKPGUID_STRING, 1);
        auto *pieceRoute = api->AppendIO(key, pieceSwitch, "Out", true);
        auto *setUsed = identity(pieces, TRUE);
        CKBOOL inactive = FALSE;
        if (!used || !pieceResult || !caseId || !pieceRoute || !setUsed ||
            api->Assign(key, used, {CKPGUID_BOOL, &inactive, sizeof inactive}) ||
            api->Assign(key, caseId, {CKPGUID_STRING, ball.m_ID.c_str(), int(ball.m_ID.size() + 1)}) ||
            api->Push(key, pieceResult, used) ||
            api->Push(key, setUsed->GetOutputParameter(0), pieceResult) ||
            !api->Link(key, pieceRoute, setUsed->GetInput(0), 0, Flow::Normal) ||
            !api->Link(key, setUsed->GetOutput(0), pieces->GetOutput(0), 0, Flow::Normal))
            return BML_ERROR_FAIL;

        auto *state = static_cast<CKParameterIn *>(api->AppendParameter(key, fadeout, name, CKPGUID_BOOL, 1));
        auto *changed = static_cast<CKParameterOut *>(api->AppendParameter(key, fadeout, name, CKPGUID_BOOL, 2));
        auto *first = api->Create(key, fadeout, VT_LOGICS_BINARYSWITCH);
        auto *second = api->Create(key, fadeout, VT_LOGICS_BINARYSWITCH);
        auto *clear = identity(fadeout, FALSE);
        auto *timer = api->Create(key, fadeout, VT_LOGICS_TIMER);
        auto *activate = api->Create(key, fadeout, VT_NARRATIVES_ACTIVATESCRIPT);
        CKBOOL active = TRUE;
        float duration = 20000.0f;
        if (!state || !changed || !first || !second || !clear || !timer || !activate ||
            api->Bind(key, state, used) || api->Push(key, changed, used) ||
            api->Assign(key, timer->GetInputParameter(0), {CKPGUID_TIME, &duration, sizeof duration}) ||
            api->Assign(key, activate->GetInputParameter(0), {CKPGUID_BOOL, &active, sizeof active}) ||
            api->Assign(key, activate->GetInputParameter(1), {CKPGUID_SCRIPT, &ball.m_Reset, sizeof ball.m_Reset, true}) ||
            api->Push(key, currentUsed->GetOutputParameter(0), changed) ||
            api->Bind(key, first->GetInputParameter(0), state) ||
            api->Bind(key, second->GetInputParameter(0), state) ||
            api->Push(key, clear->GetOutputParameter(0), changed))
            return BML_ERROR_FAIL;
        if (!link(currentUsed, 0, first) || !link(first, 1, first, 0, 1) ||
            !link(first, 0, clear) || !link(clear, 0, timer) || !link(timer, 1, second) ||
            !link(second, 1, timer, 1, 1) || !link(timer, 0, activate) ||
            !link(second, 0, activate) || !link(activate, 0, first, 0, 1))
            return BML_ERROR_FAIL;
    }
    return BML_OK;
}

const char *BuildGameplayEdit(Edits &edits, const GraphSnapshot &root, CKAttributeType trafoType,
                              const Balls &balls) {
    auto manager = Child(root, "BallManager");
    if (!AddPhysicalize(edits, Child(Child(manager, "New Ball"), "physicalize new Ball"), balls))
        return "BallManager/physicalize new Ball";
    if (!ExtendResetBallPieces(edits, Child(Child(manager, "Deactivate Ball"), "reset Ballpieces"), balls))
        return "BallManager/reset Ballpieces";
    if (!AddAttributes(edits, Child(Child(root, "Init Ingame"), "set Trafo-Attribute"), balls, trafoType))
        return "Init Ingame/set Trafo-Attribute";

    auto trafo = Child(root, "Trafo Manager");
    auto pieces = Child(trafo, "set Piecesflag");
    auto pieceSwitch = pieces.FindFirst("Switch On Parameter").ValueOr({});
    auto fadeout = Child(trafo, "Fadeout Manager");
    NodeView currentUsed;
    for (auto &node : fadeout.Nodes()) {
        auto *bb = GraphRuntime::Native(node);
        if (!bb || bb->GetPrototypeGuid() != VT_LOGICS_IDENTITY || bb->GetInputParameterCount() != 3)
            continue;
        if (currentUsed.IsValid())
            return "Trafo Manager/Fadeout Manager/Identity";
        currentUsed = node;
    }
    if (!pieceSwitch.IsValid() || !currentUsed.IsValid())
        return "Trafo Manager/Fadeout Manager/Identity";
    auto &flags = edits.emplace_back(trafo.Edit());
    if (GraphRuntime::Extend(flags, [pieceSwitch, currentUsed, balls](uint64_t key) {
            return InstallPieceFlags(key, GraphRuntime::Native(pieceSwitch), GraphRuntime::Native(currentUsed), balls);
        }))
        return "Trafo Manager/set Piecesflag";

    if (!AddPhysicalize(edits, Child(trafo, "physicalize new Ball"), balls))
        return "Trafo Manager/physicalize new Ball";
    auto explosion = Child(trafo, "start Explosion");
    auto explosionSwitch = explosion.FindFirst("Switch On Parameter").ValueOr({});
    auto scripts = explosion.FindFirst("Parameter Selector").ValueOr({});
    auto setBall = Child(trafo, "set new Ball");
    auto ballSwitch = setBall.FindFirst("Switch On Parameter").ValueOr({});
    auto objects = setBall.FindFirst("Parameter Selector").ValueOr({});
    if (!explosionSwitch.IsValid() || !scripts.IsValid() || !ballSwitch.IsValid() || !objects.IsValid())
        return "Trafo Manager/ball selectors";
    auto explosionEdit = explosion.Edit();
    auto ballEdit = setBall.Edit();
    for (const auto &ball : balls) {
        auto explosionRoute = AddCase(explosionEdit, explosionSwitch, ball.m_ID);
        explosionEdit.Set(explosionEdit.AppendPin(scripts, "Pin", BML_BehaviorStringType()),
                          "Ball_Explosion_" + ball.m_Name);
        explosionEdit.Flow(explosionRoute, explosionEdit.AppendIn(scripts, "In"));
        auto route = AddCase(ballEdit, ballSwitch, ball.m_ID);
        ballEdit.Set(ballEdit.AppendPin(objects, "Pin", BML_BehaviorEntityType()), ball.m_BallObj);
        ballEdit.Flow(route, ballEdit.AppendIn(objects, "In"));
    }
    edits.push_back(std::move(explosionEdit));
    edits.push_back(std::move(ballEdit));
    return nullptr;
}

} // namespace

NewBallTypeMod::NewBallTypeMod(ModContext *context) : IMod(context), m_Context(*context) {}

void NewBallTypeMod::OnUnload() {
    CloseBallBehaviorPatch("unload");
    m_GameplayScript = {};
    m_EventHandler = {};
    m_BallPatchPending = false;
}

void NewBallTypeMod::OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                                  CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                                  XObjectArray *objArray, CKObject *masterObj) {
    if (!strcmp(filename, "3D Entities\\Balls.nmo"))
        OnLoadBalls(objArray);

    if (!strcmp(filename, "3D Entities\\Levelinit.nmo"))
        OnLoadLevelinit(objArray);

    if (!strcmp(filename, "3D Entities\\Sound.nmo"))
        OnLoadSounds(objArray);
}

void NewBallTypeMod::OnLoadScript(const char *filename, CKBehavior *script) {
    if (!script || !script->GetName())
        return;
    BML_ObjectRef *target = nullptr;
    if (!std::strcmp(script->GetName(), "Gameplay_Ingame"))
        target = &m_GameplayScript;
    else if (!std::strcmp(script->GetName(), "Event_handler"))
        target = &m_EventHandler;
    if (!target)
        return;

    if (!UniqueGameScript(m_BML->GetCKContext(), script)) {
        *target = {};
        GetLogger()->Error("Ambiguous gameplay script: %s", script->GetName());
        CloseBallBehaviorPatch("script replacement");
        return;
    }
    if (m_Context.ObjectRefs().Resolve(*target) == script && m_BallPatch.IsValid())
        return;
    *target = m_Context.ObjectRefs().Issue(script);
    m_BallPatchPending = true;
}

void NewBallTypeMod::OnProcess() {
    InstallBallBehaviorPatch();
}

void NewBallTypeMod::OnExitGame() {
    CloseBallBehaviorPatch("world teardown");
    m_GameplayScript = {};
    m_EventHandler = {};
    m_BallPatchPending = false;
}

void NewBallTypeMod::RegisterBallType(const char *ballFile, const char *ballId, const char *ballName,
                                      const char *objName, float friction, float elasticity, float mass,
                                      const char *collGroup, float linearDamp, float rotDamp, float force,
                                      float radius) {
    m_BallTypes.emplace_back();
    BallTypeInfo &info = m_BallTypes.back();

    info.m_File = ballFile;
    info.m_ID = ballId;
    info.m_Name = ballName;
    info.m_ObjName = objName;

    info.m_Radius = radius;

    info.m_Friction = friction;
    info.m_Elasticity = elasticity;
    info.m_Mass = mass;
    info.m_CollGroup = collGroup;
    info.m_LinearDamp = linearDamp;
    info.m_RotDamp = rotDamp;
    info.m_Force = force;

    GetLogger()->Info("Registered New Ball Type: %s", ballName);
}

void NewBallTypeMod::RegisterFloorType(const char *floorName, float friction, float elasticity, float mass,
                                       const char *collGroup, bool enableColl) {
    m_FloorTypes.emplace_back();
    FloorTypeInfo &info = m_FloorTypes.back();

    info.m_Name = floorName;

    info.m_Friction = friction;
    info.m_Elasticity = elasticity;
    info.m_Mass = mass;
    info.m_CollGroup = collGroup;
    info.m_EnableColl = enableColl;

    GetLogger()->Info("Registered New Floor Type: %s", floorName);
}

void NewBallTypeMod::RegisterModulBall(const char *modulName, bool fixed, float friction, float elasticity, float mass,
                                       const char *collGroup, bool frozen, bool enableColl, bool calcMassCenter,
                                       float linearDamp, float rotDamp, float radius) {
    m_ModulBalls.emplace_back();
    ModulBallInfo &info = m_ModulBalls.back();

    info.m_Name = modulName;

    info.m_Fixed = fixed;
    info.m_Friction = friction;
    info.m_Elasticity = elasticity;
    info.m_Mass = mass;
    info.m_CollGroup = collGroup;
    info.m_Frozen = frozen;
    info.m_EnableColl = enableColl;
    info.m_MassCenter = calcMassCenter;
    info.m_LinearDamp = linearDamp;
    info.m_RotDamp = rotDamp;
    info.m_Radius = radius;

    GetLogger()->Info("Registered New Modul Ball Type: %s", modulName);
}

void NewBallTypeMod::RegisterModulConvex(const char *modulName, bool fixed, float friction, float elasticity,
                                         float mass, const char *collGroup, bool frozen, bool enableColl,
                                         bool calcMassCenter, float linearDamp, float rotDamp) {
    m_ModulConvexes.emplace_back();
    ModulConvexInfo &info = m_ModulConvexes.back();

    info.m_Name = modulName;

    info.m_Fixed = fixed;
    info.m_Friction = friction;
    info.m_Elasticity = elasticity;
    info.m_Mass = mass;
    info.m_CollGroup = collGroup;
    info.m_Frozen = frozen;
    info.m_EnableColl = enableColl;
    info.m_MassCenter = calcMassCenter;
    info.m_LinearDamp = linearDamp;
    info.m_RotDamp = rotDamp;

    GetLogger()->Info("Registered New Modul Convex Type: %s", modulName);
}

void NewBallTypeMod::RegisterTrafo(const char *modulName) {
    m_Moduls.emplace_back();
    ModulInfo &info = m_Moduls.back();

    info.m_Name = modulName;
    info.m_Type = 0;

    GetLogger()->Info("Registered New Ball Transformer Type: %s", modulName);
}

void NewBallTypeMod::RegisterModul(const char *modulName) {
    m_Moduls.emplace_back();
    ModulInfo &info = m_Moduls.back();

    info.m_Name = modulName;
    info.m_Type = 1;

    GetLogger()->Info("Registered New Modul Type: %s", modulName);
}

void NewBallTypeMod::OnLoadBalls(XObjectArray *objArray) {
    auto *physicsBall = m_BML->GetArrayByName("Physicalize_GameBall");
    auto *allBalls = m_BML->GetGroupByName("All_Balls");
    std::string path = "3D Entities\\";
    CK3dEntity *ballMF = m_BML->Get3dEntityByName("Balls_MF");
    CKContext *context = m_BML->GetCKContext();
    if (!context || !physicsBall || !allBalls || !ballMF) {
        GetLogger()->Error(
            "Cannot load registered ball types: base ball objects are unavailable");
        return;
    }

    for (BallTypeInfo &info: m_BallTypes) {
        BB::LoadOptions options;
        // Existing 0.3.x registrations use the active code page.
        options.File = utils::Utf16ToUtf8(utils::AnsiToUtf16(path + info.m_File));
        auto loaded = GraphRuntime::System(context).Call(BB::LoadObject(options));
        if (!loaded) {
            GetLogger()->Error("Cannot load ball type %s (%d)", info.m_Name.c_str(), loaded.Code());
            return;
        }

        CKGroup *all = nullptr;
        CK3dObject *ball = nullptr;
        CKGroup *pieces = nullptr;
        CK3dEntity *frame = nullptr;
        CKBehavior *explode = nullptr;
        info.m_BallObj = {};
        info.m_Reset = {};

        std::string allGroup = "All_" + info.m_ObjName;
        std::string piecesGroup = info.m_ObjName + "_Pieces";
        std::string piecesFrame = info.m_ObjName + "Pieces_Frame";
        std::string explosion = "Ball_Explosion_" + info.m_Name;
        std::string reset = "Ball_ResetPieces_" + info.m_Name;

        for (BML_ObjectRef reference : loaded.Value().Objects) {
            CKObject *obj = m_Context.ObjectRefs().Resolve(reference);
            if (!obj || !obj->GetName())
                continue;
            const char *name = obj->GetName();
            if (allGroup == name && CKIsChildClassOf(obj, CKCID_GROUP))
                all = static_cast<CKGroup *>(obj);
            if (info.m_ObjName == name &&
                CKIsChildClassOf(obj, CKCID_3DOBJECT))
                ball = static_cast<CK3dObject *>(obj);
            if (piecesGroup == name && CKIsChildClassOf(obj, CKCID_GROUP))
                pieces = static_cast<CKGroup *>(obj);
            if (piecesFrame == name &&
                CKIsChildClassOf(obj, CKCID_3DENTITY))
                frame = static_cast<CK3dEntity *>(obj);
            if (explosion == name && CKIsChildClassOf(obj, CKCID_BEHAVIOR))
                explode = static_cast<CKBehavior *>(obj);
            if (reset == name && CKIsChildClassOf(obj, CKCID_BEHAVIOR))
                info.m_Reset = reference;
        }

        if (!all || !ball || !pieces || !frame || !explode || !info.m_Reset.Domain) {
            GetLogger()->Error(
                "Cannot register ball type %s: its loaded object set is incomplete",
                info.m_Name.c_str());
            return;
        }

        info.m_BallObj = m_Context.ObjectRefs().Issue(ball);
        ball->SetParent(ballMF);
        frame->SetParent(ballMF);

        physicsBall->AddRow();
        int row = physicsBall->GetRowCount() - 1;

        physicsBall->SetElementStringValue(row, 0, (CKSTRING) info.m_ObjName.c_str());
        physicsBall->SetElementValue(row, 1, &info.m_Friction);
        physicsBall->SetElementValue(row, 2, &info.m_Elasticity);
        physicsBall->SetElementValue(row, 3, &info.m_Mass);
        physicsBall->SetElementStringValue(row, 4, (CKSTRING) info.m_CollGroup.c_str());
        physicsBall->SetElementValue(row, 5, &info.m_LinearDamp);
        physicsBall->SetElementValue(row, 6, &info.m_RotDamp);
        physicsBall->SetElementValue(row, 7, &info.m_Force);

        for (int i = 0; i < all->GetObjectCount(); i++)
            allBalls->AddObject(all->GetObject(i));
    }

    m_BallPatchPending = true;
    GetLogger()->Info("New Ball Types Registered");
}

void NewBallTypeMod::OnLoadLevelinit(XObjectArray *objArray) {
    CKDataArray *phGroups = m_BML->GetArrayByName("PH_Groups");
    CKDataArray *physBalls = m_BML->GetArrayByName("Physicalize_Balls");
    CKDataArray *physConvexs = m_BML->GetArrayByName("Physicalize_Convex");
    CKDataArray *physFloors = m_BML->GetArrayByName("Physicalize_Floors");

    for (ModulInfo &info: m_Moduls) {
        phGroups->AddRow();
        int row = phGroups->GetRowCount() - 1;
        phGroups->SetElementStringValue(row, 0, (CKSTRING) info.m_Name.c_str());
        int activation = 1;
        phGroups->SetElementValue(row, 2, &activation);
        phGroups->SetElementValue(row, 3, &info.m_Type);
    }

    for (FloorTypeInfo &info: m_FloorTypes) {
        physFloors->AddRow();
        int row = physFloors->GetRowCount() - 1;
        physFloors->SetElementStringValue(row, 0, (CKSTRING) info.m_Name.c_str());
        physFloors->SetElementValue(row, 1, &info.m_Friction);
        physFloors->SetElementValue(row, 2, &info.m_Elasticity);
        physFloors->SetElementValue(row, 3, &info.m_Mass);
        physFloors->SetElementStringValue(row, 4, (CKSTRING) info.m_CollGroup.c_str());
        physFloors->SetElementValue(row, 5, &info.m_EnableColl);
    }

    for (ModulConvexInfo &info: m_ModulConvexes) {
        physConvexs->AddRow();
        int row = physConvexs->GetRowCount() - 1;
        physConvexs->SetElementStringValue(row, 0, (CKSTRING) info.m_Name.c_str());
        physConvexs->SetElementValue(row, 1, &info.m_Fixed);
        physConvexs->SetElementValue(row, 2, &info.m_Friction);
        physConvexs->SetElementValue(row, 3, &info.m_Elasticity);
        physConvexs->SetElementValue(row, 4, &info.m_Mass);
        physConvexs->SetElementStringValue(row, 5, (CKSTRING) info.m_CollGroup.c_str());
        physConvexs->SetElementValue(row, 6, &info.m_Frozen);
        physConvexs->SetElementValue(row, 7, &info.m_EnableColl);
        physConvexs->SetElementValue(row, 8, &info.m_MassCenter);
        physConvexs->SetElementValue(row, 9, &info.m_LinearDamp);
        physConvexs->SetElementValue(row, 10, &info.m_RotDamp);

        phGroups->AddRow();
        row = phGroups->GetRowCount() - 1;
        phGroups->SetElementStringValue(row, 0, (CKSTRING) info.m_Name.c_str());
        int activation = 2, reset = 2;
        phGroups->SetElementValue(row, 2, &activation);
        phGroups->SetElementValue(row, 3, &reset);
    }

    for (ModulBallInfo &info: m_ModulBalls) {
        physBalls->AddRow();
        int row = physBalls->GetRowCount() - 1;
        physBalls->SetElementStringValue(row, 0, (CKSTRING) info.m_Name.c_str());
        physBalls->SetElementValue(row, 1, &info.m_Fixed);
        physBalls->SetElementValue(row, 2, &info.m_Friction);
        physBalls->SetElementValue(row, 3, &info.m_Elasticity);
        physBalls->SetElementValue(row, 4, &info.m_Mass);
        physBalls->SetElementStringValue(row, 5, (CKSTRING) info.m_CollGroup.c_str());
        physBalls->SetElementValue(row, 6, &info.m_Frozen);
        physBalls->SetElementValue(row, 7, &info.m_EnableColl);
        physBalls->SetElementValue(row, 8, &info.m_MassCenter);
        physBalls->SetElementValue(row, 9, &info.m_LinearDamp);
        physBalls->SetElementValue(row, 10, &info.m_RotDamp);
        physBalls->SetElementValue(row, 11, &info.m_Radius);

        phGroups->AddRow();
        row = phGroups->GetRowCount() - 1;
        phGroups->SetElementStringValue(row, 0, (CKSTRING) info.m_Name.c_str());
        int activation = 3, reset = 2;
        phGroups->SetElementValue(row, 2, &activation);
        phGroups->SetElementValue(row, 3, &reset);
    }

    m_BML->SetIC(phGroups);

    GetLogger()->Info("New Modul & Floor Types Registered");
}

void NewBallTypeMod::OnLoadSounds(XObjectArray *objArray) {
    CKDataArray *ballSound = m_BML->GetArrayByName("BallSound");

    for (BallTypeInfo &info: m_BallTypes) {
        std::string roll = "Roll_" + info.m_Name;
        std::string hit = "Hit_" + info.m_Name;

        ballSound->AddRow();
        int row = ballSound->GetRowCount() - 1;
        ballSound->SetElementStringValue(row, 0, (CKSTRING) info.m_ObjName.c_str());
        ballSound->SetElementStringValue(row, 1, (CKSTRING) ((roll + "_Stone").c_str()));
        ballSound->SetElementStringValue(row, 2, (CKSTRING) ((roll + "_Wood").c_str()));
        ballSound->SetElementStringValue(row, 3, (CKSTRING) ((roll + "_Metal").c_str()));
        ballSound->SetElementStringValue(row, 4, (CKSTRING) ((hit + "_Stone").c_str()));
        ballSound->SetElementStringValue(row, 5, (CKSTRING) ((hit + "_Wood").c_str()));
        ballSound->SetElementStringValue(row, 6, (CKSTRING) ((hit + "_Metal").c_str()));
        ballSound->SetElementStringValue(row, 7, (CKSTRING) ((hit + "_Dome").c_str()));
    }

    GetLogger()->Info("New Ball Sounds Registered");
}

void NewBallTypeMod::InstallBallBehaviorPatch() {
    if (!m_BallPatchPending ||
        !m_GameplayScript.Domain || !m_EventHandler.Domain)
        return;

    if (!CloseBallBehaviorPatch("replacement"))
        return;

    if (m_BallTypes.empty()) {
        m_BallPatchPending = false;
        return;
    }

    // The script and object callbacks can belong to different loads. Resolve
    // the original generations before editing a replacement gameplay graph.
    const auto &balls = m_BallTypes;
    for (const auto &ball : balls) {
        if (!m_Context.ObjectRefs().Resolve(ball.m_BallObj) || !m_Context.ObjectRefs().Resolve(ball.m_Reset)) {
            GetLogger()->Error("Cannot identify the objects for ball type %s", ball.m_Name.c_str());
            m_BallPatchPending = false;
            return;
        }
    }

    CKContext *context = m_BML->GetCKContext();
    CKAttributeManager *attributes = context ? context->GetAttributeManager() : nullptr;
    const CKAttributeType trafoType = attributes
        ? attributes->GetAttributeTypeByName("TrafoType") : -1;
    if (trafoType < 0) {
        GetLogger()->Error("Cannot author the new-ball graphs: TrafoType is unavailable");
        m_BallPatchPending = false;
        return;
    }

    auto b = GraphRuntime::System(context);
    auto events = b.Inspect(m_EventHandler).ValueOr({});
    auto gameplay = b.Inspect(m_GameplayScript).ValueOr({});
    Edits edits;
    const char *failed = BuildEventHandlerEdit(edits, events, balls);
    if (!failed)
        failed = BuildGameplayEdit(edits, gameplay, trafoType, balls);
    auto applied = failed ? Result<Patch>::Failure(BML_ERROR_NOT_FOUND)
                          : b.Commit(edits, "New balls");
    m_BallPatchPending = applied.Code() == BML_ERROR_BUSY;
    if (applied)
        m_BallPatch = applied.Take();
    else if (!m_BallPatchPending)
        GetLogger()->Error("Cannot apply the new-ball graph changes at %s (%d)",
                       failed ? failed : "commit", applied.Code());
}

bool NewBallTypeMod::CloseBallBehaviorPatch(const char *operation) {
    auto closed = m_BallPatch.Close();
    if (!closed && !GraphRuntime::RestorePending(closed.Code())) {
        GetLogger()->Error("Cannot restore new-ball graphs during %s (%d)", operation, closed.Code());
        m_BallPatchPending = false;
    }
    return !!closed;
}
