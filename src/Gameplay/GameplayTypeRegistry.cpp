#include "Gameplay/GameplayTypeRegistry.h"

#include "BML/Guids/Logics.h"
#include "BML/Guids/Narratives.h"

#include "BML/Behavior/Blocks/ObjectLoad.hpp"
#include "BML/Behavior/Blocks/Physicalize.hpp"
#include "Loader/ModContext.h"

#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

namespace BML {
namespace {

template <class T>
T *FindObject(CKContext *context, const char *name, CK_CLASSID classId) {
    if (!context || !name)
        return nullptr;
    CKObject *object = context->GetObjectByNameAndClass(const_cast<CKSTRING>(name), classId);
    return object && CKIsChildClassOf(object, classId) ? static_cast<T *>(object) : nullptr;
}

struct BallBehavior {
    BallTypeInfo Info;
    Behavior::ObjectRef Ball{};
    Behavior::ObjectRef Reset{};
    std::string Used;
};

Behavior::Edit::Node First(Behavior::Edit::Graph graph,
                           std::string_view name) {
    return graph.Require(Behavior::Named(name, 0));
}

Behavior::Status AddContext(Behavior::Status status, std::string message) {
    if (!status.Message.empty())
        message += ": " + status.Message;
    status.Message = std::move(message);
    return status;
}

Behavior::Result<void> AddPhysicalize(
    const Behavior::Session &session, Behavior::Edit::Graph graph,
    const std::vector<BallBehavior> &balls) {
    const auto physicalize = First(graph, "Physicalize");
    const auto switchOnBall = First(graph, "Switch On Parameter");
    const auto show = First(graph, "Show");
    const auto source = graph.Next(
        graph.Root().In(0), Behavior::NodePattern("Op"));

    for (const BallBehavior &ball : balls) {
        const auto ballName = graph.AppendPin(
            switchOnBall, "Pin", CKPGUID_STRING);
        graph.Bind(ballName, ball.Info.ObjName);
        const auto route = graph.AppendOut(switchOnBall, "Out");

        Behavior::Blocks::Physicalize::Options options;
        if (ball.Info.Radius > 0.0f) {
            options.Geometry = Behavior::Blocks::Physicalize::Shape::Ball;
            options.Radius = ball.Info.Radius;
        }
        auto made = Behavior::Blocks::Physicalize::Make(session, options);
        if (!made) {
            return Behavior::Result<void>::Failure(
                made.Code(), AddContext(
                    made.GetStatus(), "Could not create Physicalize for " +
                    ball.Info.Name));
        }
        const auto added = graph.Add(made.Value());
        graph.Share(added.Target(), physicalize.Target());
        for (int pin = 0; pin != 11; ++pin)
            graph.Share(added.Pin(pin), physicalize.Pin(pin));
        if (ball.Info.Radius <= 0.0f)
            graph.Bind(added.Pin(11, CKPGUID_MESH), source.Pout(0));

        graph.Flow(route, added.In(0));
        graph.Flow(added.Out(0), show.In(0));
    }
    return Behavior::Result<void>::Success();
}

void ExtendResetBallPieces(Behavior::Edit::Graph graph,
                           const std::vector<BallBehavior> &balls) {
    if (balls.empty())
        return;

    const auto sequencer = First(graph, "Sequencer");
    const auto scripts = First(graph, "Parameter Selector");
    const auto originalExit = graph.Between(
        sequencer.Out(4), graph.Root().Out(0), 0);

    std::vector<Behavior::Edit::Port> inputs;
    std::vector<Behavior::Edit::Port> outputs;
    inputs.reserve(balls.size());
    outputs.reserve(balls.size());
    for (const BallBehavior &ball : balls) {
        const auto script = graph.AppendPin(
            scripts, "Pin", CKPGUID_STRING);
        graph.Bind(script, "Ball_ResetPieces_" + ball.Info.Name);
        inputs.push_back(graph.AppendIn(scripts, "In"));
        outputs.push_back(graph.AppendOut(sequencer, "Out"));
    }

    for (std::size_t index = 0; index < inputs.size(); ++index) {
        graph.Flow(index == 0 ? sequencer.Out(4) : outputs[index - 1],
                   inputs[index]);
    }
    graph.Reconnect(originalExit, outputs.back(), graph.Root().Out(0));
}

void RemoveBallAttributes(const Behavior::Session &session,
                          Behavior::Edit::Graph graph,
                          const std::vector<BallBehavior> &balls) {
    const auto original = First(graph, "Remove Attribute");
    const auto entry = graph.Leaving(graph.Root().In(0));
    for (const BallBehavior &ball : balls) {
        auto remove = session.Use(VT_LOGICS_REMOVEATTRIBUTE);
        remove.Target(CKPGUID_BEOBJECT, ball.Ball);
        const auto added = graph.Add(remove);
        graph.Share(added.Pin(0), original.Pin(0));
        graph.Splice(entry, added);
    }
}

void BuildEventHandlerEdit(const Behavior::Session &session,
                           const std::vector<BallBehavior> &balls,
                           Behavior::Edit &edit) {
    auto root = edit.Root();

    auto resetLevel = First(root, "reset Level").Graph();
    ExtendResetBallPieces(
        First(resetLevel, "reset Ballpieces").Graph(), balls);
    auto nestedReset = First(resetLevel, "reset  Level").Graph();
    RemoveBallAttributes(
        session, First(nestedReset, "reset Level").Graph(), balls);

    auto exitLevel = First(root, "Exit Level").Graph();
    ExtendResetBallPieces(
        First(exitLevel, "reset Ballpieces").Graph(), balls);
    RemoveBallAttributes(
        session, First(exitLevel, "reset Level").Graph(), balls);
}

Behavior::Result<void> BuildGameplayEdit(
    const Behavior::Session &session, CKAttributeType trafoType,
    const std::vector<BallBehavior> &balls, Behavior::Edit &edit) {
    auto root = edit.Root();
    auto ballManager = First(root, "BallManager").Graph();
    auto newBall = First(ballManager, "New Ball").Graph();
    auto newBallPhysicalize = AddPhysicalize(
        session, First(newBall, "physicalize new Ball").Graph(), balls);
    if (!newBallPhysicalize)
        return newBallPhysicalize;
    auto deactivate = First(ballManager, "Deactivate Ball").Graph();
    ExtendResetBallPieces(
        First(deactivate, "reset Ballpieces").Graph(), balls);

    auto init = First(root, "Init Ingame").Graph();
    auto setTrafo = First(init, "set Trafo-Attribute").Graph();
    const auto setTrafoExit = setTrafo.Entering(setTrafo.Root().Out(0));
    for (const BallBehavior &ball : balls) {
        auto set = session.Use(VT_LOGICS_SETATTRIBUTE);
        set.Target(CKPGUID_BEOBJECT, ball.Ball)
            .Pins({{Behavior::At(0), Behavior::Value::As(
                CKPGUID_ATTRIBUTE, static_cast<std::int32_t>(trafoType))}});
        const auto added = setTrafo.Add(set);
        const auto value = setTrafo.AppendPin(
            added, "Attribute Value", CKPGUID_STRING);
        setTrafo.Bind(value, ball.Info.Id);
        setTrafo.Splice(setTrafoExit, added);
    }

    auto trafo = First(root, "Trafo Manager").Graph();
    const auto piecesNode = First(trafo, "set Piecesflag");
    auto pieces = piecesNode.Graph();
    const auto pieceSwitch = First(pieces, "Switch On Parameter");
    const auto fadeoutNode = First(trafo, "Fadeout Manager");
    auto fadeout = fadeoutNode.Graph();
    Behavior::NodePattern usedIdentity;
    usedIdentity.Prototype(VT_LOGICS_IDENTITY).Pins(3);
    const auto currentUsed = fadeout.Require(std::move(usedIdentity));
    auto boolIdentity = session.Use(VT_LOGICS_IDENTITY);
    boolIdentity.PinType(Behavior::At(0), CKPGUID_BOOL)
        .PoutType(Behavior::At(0), CKPGUID_BOOL);

    for (const BallBehavior &ball : balls) {
        const auto used = trafo.AppendLocal(ball.Used, CKPGUID_BOOL);

        const auto pieceResult = trafo.AppendPout(
            piecesNode, ball.Used, CKPGUID_BOOL);
        trafo.Push(pieceResult, used);
        const auto pieceInput = pieces.AppendPin(
            pieceSwitch, "Pin", CKPGUID_STRING);
        pieces.Bind(pieceInput, ball.Info.Id);
        const auto pieceRoute = pieces.AppendOut(pieceSwitch, "Out");
        const auto setUsed = pieces.Add(boolIdentity);
        pieces.Bind(setUsed.Pin(0), true);
        pieces.Push(setUsed.Pout(0),
                    pieces.Root().Pout(ball.Used, CKPGUID_BOOL));
        pieces.Flow(pieceRoute, setUsed.In());
        pieces.Flow(setUsed.Out(), pieces.Root().Out(0));

        const auto usedInput = trafo.AppendPin(
            fadeoutNode, ball.Used, CKPGUID_BOOL);
        const auto usedResult = trafo.AppendPout(
            fadeoutNode, ball.Used, CKPGUID_BOOL);
        trafo.Bind(usedInput, used);
        trafo.Push(usedResult, used);

        const auto firstSwitch = fadeout.Add(
            session.Use(VT_LOGICS_BINARYSWITCH));
        const auto secondSwitch = fadeout.Add(
            session.Use(VT_LOGICS_BINARYSWITCH));
        const auto clearUsed = fadeout.Add(boolIdentity);
        fadeout.Bind(clearUsed.Pin(0), false);

        auto timerBlock = session.Use(VT_LOGICS_TIMER);
        timerBlock.Pins({{Behavior::At(0), Behavior::Value::As(
            CKPGUID_TIME, 20000.0f)}});
        const auto timer = fadeout.Add(timerBlock);

        auto activateBlock = session.Use(VT_NARRATIVES_ACTIVATESCRIPT);
        activateBlock.Pins({
            {Behavior::At(0), true},
            {Behavior::At(1),
             Behavior::Value::Object(CKPGUID_SCRIPT, ball.Reset)}});
        const auto activate = fadeout.Add(activateBlock);

        const auto state = fadeout.Root().Pin(ball.Used, CKPGUID_BOOL);
        const auto changed = fadeout.Root().Pout(ball.Used, CKPGUID_BOOL);
        fadeout.Push(currentUsed.Pout(0), changed);
        fadeout.Share(firstSwitch.Pin(0), state);
        fadeout.Share(secondSwitch.Pin(0), state);
        fadeout.Push(clearUsed.Pout(0), changed);

        fadeout.Flow(currentUsed.Out(), firstSwitch.In());
        fadeout.FlowCycle(firstSwitch.Out(1), firstSwitch.In(), 1);
        fadeout.Flow(firstSwitch.Out(0), clearUsed.In());
        fadeout.Flow(clearUsed.Out(), timer.In(0));
        fadeout.Flow(timer.Out(1), secondSwitch.In());
        fadeout.FlowCycle(secondSwitch.Out(1), timer.In(1), 1);
        fadeout.Flow(timer.Out(0), activate.In());
        fadeout.Flow(secondSwitch.Out(0), activate.In());
        fadeout.FlowCycle(activate.Out(), firstSwitch.In(), 1);
    }

    auto trafoPhysicalize = AddPhysicalize(
        session, First(trafo, "physicalize new Ball").Graph(), balls);
    if (!trafoPhysicalize)
        return trafoPhysicalize;

    auto explosion = First(trafo, "start Explosion").Graph();
    const auto explosionSwitch = First(explosion, "Switch On Parameter");
    const auto explosionScripts = First(explosion, "Parameter Selector");
    auto setBall = First(trafo, "set new Ball").Graph();
    const auto ballSwitch = First(setBall, "Switch On Parameter");
    const auto ballObjects = First(setBall, "Parameter Selector");
    for (const BallBehavior &ball : balls) {
        const auto explosionId = explosion.AppendPin(
            explosionSwitch, "Pin", CKPGUID_STRING);
        explosion.Bind(explosionId, ball.Info.Id);
        const auto explosionRoute = explosion.AppendOut(
            explosionSwitch, "Out");
        const auto explosionName = explosion.AppendPin(
            explosionScripts, "Pin", CKPGUID_STRING);
        explosion.Bind(
            explosionName, "Ball_Explosion_" + ball.Info.Name);
        const auto explosionIn = explosion.AppendIn(explosionScripts, "In");
        explosion.Flow(explosionRoute, explosionIn);

        const auto ballId = setBall.AppendPin(
            ballSwitch, "Pin", CKPGUID_STRING);
        setBall.Bind(ballId, ball.Info.Id);
        const auto ballRoute = setBall.AppendOut(ballSwitch, "Out");
        const auto ballObject = setBall.AppendPin(
            ballObjects, "Pin", CKPGUID_3DENTITY);
        setBall.Bind(
            ballObject,
            Behavior::Value::Object(CKPGUID_3DENTITY, ball.Ball));
        const auto ballIn = setBall.AppendIn(ballObjects, "In");
        setBall.Flow(ballRoute, ballIn);
    }

    return Behavior::Result<void>::Success();
}

} // namespace

GameplayTypeRegistry::GameplayTypeRegistry(ModContext &context) noexcept
    : m_Context(context) {}

bool GameplayTypeRegistry::Start() {
    if (m_Started)
        return true;
    if (m_Context.LoaderContextHandle() == 0) {
        m_Logger.Error("Cannot start GameplayTypeRegistry before the BML owner is registered");
        return false;
    }
    auto opened = Behavior::Session::Open(m_Context.LoaderContextHandle());
    if (!opened) {
        m_Logger.Error("Behavior authoring is unavailable for gameplay types: %s",
                       opened.GetStatus().Message.empty() ? "could not open the owner session"
                                                          : opened.GetStatus().Message.c_str());
        return false;
    }
    m_Behavior = std::move(opened).Value();
    m_Started = true;
    return true;
}

bool GameplayTypeRegistry::Stop() {
    if (!CloseBallBehaviorPatch("unload"))
        return false;
    m_Behavior.Reset();
    m_GameplayScript = {};
    m_EventHandler = {};
    m_BallPatchPending = false;
    m_PhysicsBall = nullptr;
    m_AllBalls = nullptr;
    m_BallTypes.clear();
    m_FloorTypes.clear();
    m_Moduls.clear();
    m_ModulConvexes.clear();
    m_ModulBalls.clear();
    m_Started = false;
    return true;
}

void GameplayTypeRegistry::OnLoadObject(const char *filename, XObjectArray *) {
    if (!filename)
        return;
    if (!std::strcmp(filename, "3D Entities\\Balls.nmo"))
        OnLoadBalls();

    if (!std::strcmp(filename, "3D Entities\\Levelinit.nmo"))
        OnLoadLevelinit();

    if (!std::strcmp(filename, "3D Entities\\Sound.nmo"))
        OnLoadSounds();
}

void GameplayTypeRegistry::OnLoadScript(CKBehavior *script) {
    if (!m_Behavior || !script || !script->GetName())
        return;
    Behavior::ObjectRef *target = nullptr;
    if (!std::strcmp(script->GetName(), "Gameplay_Ingame"))
        target = &m_GameplayScript;
    else if (!std::strcmp(script->GetName(), "Event_handler"))
        target = &m_EventHandler;
    if (!target)
        return;

    auto reference = m_Behavior.Reference(script);
    if (!reference) {
        m_Logger.Error("Cannot identify %s for Behavior authoring: %s",
                       script->GetName(),
                       reference.GetStatus().Message.empty() ? "object reference creation failed"
                                                             : reference.GetStatus().Message.c_str());
        return;
    }
    *target = reference.Value();
    m_BallPatchPending = true;
}

void GameplayTypeRegistry::OnProcess() {
    InstallBallBehaviorPatch();
}

void GameplayTypeRegistry::OnExitGame() {
    CloseBallBehaviorPatch("world teardown");
    m_GameplayScript = {};
    m_EventHandler = {};
    m_BallPatchPending = false;
}

void GameplayTypeRegistry::CleanupOwner(const std::string &owner) {
    auto pending = [&](const auto &info) { return info.Owner == owner && !info.Applied; };
    std::erase_if(m_BallTypes, pending);
    std::erase_if(m_FloorTypes, pending);
    std::erase_if(m_ModulBalls, pending);
    std::erase_if(m_ModulConvexes, pending);
    std::erase_if(m_Moduls, pending);
}

void GameplayTypeRegistry::RegisterBallType(const std::string &owner, const char *ballFile,
                                            const char *ballId, const char *ballName,
                                            const char *objName, float friction, float elasticity,
                                            float mass, const char *collGroup, float linearDamp,
                                            float rotDamp, float force, float radius) {
    BallTypeInfo info{};
    info.Owner = owner;

    info.File = ballFile;
    info.Id = ballId;
    info.Name = ballName;
    info.ObjName = objName;

    info.Radius = radius;

    info.Friction = friction;
    info.Elasticity = elasticity;
    info.Mass = mass;
    info.CollGroup = collGroup;
    info.LinearDamp = linearDamp;
    info.RotDamp = rotDamp;
    info.Force = force;

    m_BallTypes.push_back(std::move(info));
    m_Logger.Info("Registered New Ball Type: %s", ballName);
}

void GameplayTypeRegistry::RegisterFloorType(const std::string &owner, const char *floorName,
                                             float friction, float elasticity, float mass,
                                             const char *collGroup, bool enableColl) {
    FloorTypeInfo info{};
    info.Owner = owner;

    info.Name = floorName;

    info.Friction = friction;
    info.Elasticity = elasticity;
    info.Mass = mass;
    info.CollGroup = collGroup;
    info.EnableColl = enableColl;

    m_FloorTypes.push_back(std::move(info));
    m_Logger.Info("Registered New Floor Type: %s", floorName);
}

void GameplayTypeRegistry::RegisterModulBall(const std::string &owner, const char *modulName,
                                             bool fixed, float friction, float elasticity,
                                             float mass, const char *collGroup, bool frozen,
                                             bool enableColl, bool calcMassCenter,
                                             float linearDamp, float rotDamp, float radius) {
    ModulBallInfo info{};
    info.Owner = owner;

    info.Name = modulName;

    info.Fixed = fixed;
    info.Friction = friction;
    info.Elasticity = elasticity;
    info.Mass = mass;
    info.CollGroup = collGroup;
    info.Frozen = frozen;
    info.EnableColl = enableColl;
    info.MassCenter = calcMassCenter;
    info.LinearDamp = linearDamp;
    info.RotDamp = rotDamp;
    info.Radius = radius;

    m_ModulBalls.push_back(std::move(info));
    m_Logger.Info("Registered New Modul Ball Type: %s", modulName);
}

void GameplayTypeRegistry::RegisterModulConvex(const std::string &owner, const char *modulName,
                                               bool fixed, float friction, float elasticity,
                                               float mass, const char *collGroup, bool frozen,
                                               bool enableColl, bool calcMassCenter,
                                               float linearDamp, float rotDamp) {
    ModulConvexInfo info{};
    info.Owner = owner;

    info.Name = modulName;

    info.Fixed = fixed;
    info.Friction = friction;
    info.Elasticity = elasticity;
    info.Mass = mass;
    info.CollGroup = collGroup;
    info.Frozen = frozen;
    info.EnableColl = enableColl;
    info.MassCenter = calcMassCenter;
    info.LinearDamp = linearDamp;
    info.RotDamp = rotDamp;

    m_ModulConvexes.push_back(std::move(info));
    m_Logger.Info("Registered New Modul Convex Type: %s", modulName);
}

void GameplayTypeRegistry::RegisterTrafo(const std::string &owner, const char *modulName) {
    ModulInfo info{};
    info.Owner = owner;

    info.Name = modulName;
    info.Type = 0;

    m_Moduls.push_back(std::move(info));
    m_Logger.Info("Registered New Ball Transformer Type: %s", modulName);
}

void GameplayTypeRegistry::RegisterModul(const std::string &owner, const char *modulName) {
    ModulInfo info{};
    info.Owner = owner;

    info.Name = modulName;
    info.Type = 1;

    m_Moduls.push_back(std::move(info));
    m_Logger.Info("Registered New Modul Type: %s", modulName);
}

void GameplayTypeRegistry::OnLoadBalls() {
    CKContext *context = m_Context.GetCKContext();
    if (!context)
        return;
    m_PhysicsBall = FindObject<CKDataArray>(context, "Physicalize_GameBall", CKCID_DATAARRAY);
    m_AllBalls = FindObject<CKGroup>(context, "All_Balls", CKCID_GROUP);
    CK3dEntity *ballMF = FindObject<CK3dEntity>(context, "Balls_MF", CKCID_3DENTITY);
    if (!m_Behavior || !m_PhysicsBall || !m_AllBalls || !ballMF) {
        m_Logger.Error("Cannot load registered ball types: the Behavior session or "
                       "base ball objects are unavailable");
        return;
    }

    for (BallTypeInfo &info : m_BallTypes) {
        info.Applied = true;
        Behavior::Blocks::ObjectLoad::Options options;
        options.File = "3D Entities\\" + info.File;
        auto block = Behavior::Blocks::ObjectLoad::Make(m_Behavior, options);
        if (!block) {
            m_Logger.Error("Cannot configure Object Load for ball type %s: %s",
                           info.Name.c_str(),
                           block.GetStatus().Message.empty() ? "the Block was rejected"
                                                             : block.GetStatus().Message.c_str());
            return;
        }
        auto called = block->Call("Load", Behavior::Signals(1).Pouts());
        if (!called) {
            m_Logger.Error("Cannot load ball type %s: %s",
                           info.Name.c_str(),
                           called.GetStatus().Message.empty() ? "Object Load could not execute"
                                                              : called.GetStatus().Message.c_str());
            return;
        }
        Behavior::Call call = std::move(called).Value();
        auto captured = call.TakeFrames();
        if (!captured || captured->Empty()) {
            m_Logger.Error("Cannot load ball type %s: Object Load produced no Frame",
                           info.Name.c_str());
            return;
        }
        Behavior::Frames frames = std::move(captured).Value();
        const Behavior::Frame frame = frames[frames.Size() - 1];
        if (!frame.HasOut("Loaded") || frame.HasOut("Failed")) {
            m_Logger.Error("Cannot load ball type %s: Object Load did not activate Loaded",
                           info.Name.c_str());
            return;
        }
        auto loaded = frame.Pout<Behavior::ObjectList>("Loaded Objects");
        if (!loaded) {
            m_Logger.Error("Cannot read the objects loaded for ball type %s: %s",
                           info.Name.c_str(),
                           loaded.GetStatus().Message.empty() ? "Loaded Objects is unavailable"
                                                              : loaded.GetStatus().Message.c_str());
            return;
        }

        info.AllGroup = nullptr;
        info.BallObj = nullptr;
        info.PiecesGroup = nullptr;
        info.PiecesFrame = nullptr;
        info.Explosion = nullptr;
        info.Reset = nullptr;

        std::string allGroup = "All_" + info.ObjName;
        std::string piecesGroup = info.ObjName + "_Pieces";
        std::string piecesFrame = info.ObjName + "Pieces_Frame";
        std::string explosion = "Ball_Explosion_" + info.Name;
        std::string reset = "Ball_ResetPieces_" + info.Name;

        for (Behavior::ObjectRef reference : loaded.Value()) {
            CKObject *obj = m_Context.ObjectRefs().Resolve(
                {reference.Domain, reference.Slot, reference.Generation});
            if (!obj || !obj->GetName())
                continue;
            const char *name = obj->GetName();
            if (allGroup == name && CKIsChildClassOf(obj, CKCID_GROUP))
                info.AllGroup = static_cast<CKGroup *>(obj);
            if (info.ObjName == name &&
                CKIsChildClassOf(obj, CKCID_3DOBJECT))
                info.BallObj = static_cast<CK3dObject *>(obj);
            if (piecesGroup == name && CKIsChildClassOf(obj, CKCID_GROUP))
                info.PiecesGroup = static_cast<CKGroup *>(obj);
            if (piecesFrame == name &&
                CKIsChildClassOf(obj, CKCID_3DENTITY))
                info.PiecesFrame = static_cast<CK3dEntity *>(obj);
            if (explosion == name && CKIsChildClassOf(obj, CKCID_BEHAVIOR))
                info.Explosion = static_cast<CKBehavior *>(obj);
            if (reset == name && CKIsChildClassOf(obj, CKCID_BEHAVIOR))
                info.Reset = static_cast<CKBehavior *>(obj);
        }

        if (!info.AllGroup ||
            !info.BallObj ||
            !info.PiecesGroup ||
            !info.PiecesFrame ||
            !info.Explosion ||
            !info.Reset) {
            m_Logger.Error("Cannot register ball type %s: its loaded object set is incomplete",
                           info.Name.c_str());
            return;
        }

        info.BallObj->SetParent(ballMF);
        info.PiecesFrame->SetParent(ballMF);

        m_PhysicsBall->AddRow();
        int row = m_PhysicsBall->GetRowCount() - 1;

        m_PhysicsBall->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.ObjName.c_str()));
        m_PhysicsBall->SetElementValue(row, 1, &info.Friction);
        m_PhysicsBall->SetElementValue(row, 2, &info.Elasticity);
        m_PhysicsBall->SetElementValue(row, 3, &info.Mass);
        m_PhysicsBall->SetElementStringValue(row, 4, const_cast<CKSTRING>(info.CollGroup.c_str()));
        m_PhysicsBall->SetElementValue(row, 5, &info.LinearDamp);
        m_PhysicsBall->SetElementValue(row, 6, &info.RotDamp);
        m_PhysicsBall->SetElementValue(row, 7, &info.Force);

        for (int i = 0; i < info.AllGroup->GetObjectCount(); i++)
            m_AllBalls->AddObject(info.AllGroup->GetObject(i));
    }

    m_BallPatchPending = true;
    m_Logger.Info("New Ball Types Registered");
}

void GameplayTypeRegistry::OnLoadLevelinit() {
    CKContext *context = m_Context.GetCKContext();
    if (!context)
        return;
    CKDataArray *phGroups = FindObject<CKDataArray>(context, "PH_Groups", CKCID_DATAARRAY);
    CKDataArray *physBalls = FindObject<CKDataArray>(context, "Physicalize_Balls", CKCID_DATAARRAY);
    CKDataArray *physConvexs = FindObject<CKDataArray>(context, "Physicalize_Convex", CKCID_DATAARRAY);
    CKDataArray *physFloors = FindObject<CKDataArray>(context, "Physicalize_Floors", CKCID_DATAARRAY);
    if (!phGroups || !physBalls || !physConvexs || !physFloors) {
        m_Logger.Error("Cannot register modules and floors: physics arrays are missing");
        return;
    }

    for (ModulInfo &info : m_Moduls) {
        info.Applied = true;
        phGroups->AddRow();
        int row = phGroups->GetRowCount() - 1;
        phGroups->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.Name.c_str()));
        int activation = 1;
        phGroups->SetElementValue(row, 2, &activation);
        phGroups->SetElementValue(row, 3, &info.Type);
    }

    for (FloorTypeInfo &info : m_FloorTypes) {
        info.Applied = true;
        physFloors->AddRow();
        int row = physFloors->GetRowCount() - 1;
        physFloors->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.Name.c_str()));
        physFloors->SetElementValue(row, 1, &info.Friction);
        physFloors->SetElementValue(row, 2, &info.Elasticity);
        physFloors->SetElementValue(row, 3, &info.Mass);
        physFloors->SetElementStringValue(row, 4, const_cast<CKSTRING>(info.CollGroup.c_str()));
        physFloors->SetElementValue(row, 5, &info.EnableColl);
    }

    for (ModulConvexInfo &info : m_ModulConvexes) {
        info.Applied = true;
        physConvexs->AddRow();
        int row = physConvexs->GetRowCount() - 1;
        physConvexs->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.Name.c_str()));
        physConvexs->SetElementValue(row, 1, &info.Fixed);
        physConvexs->SetElementValue(row, 2, &info.Friction);
        physConvexs->SetElementValue(row, 3, &info.Elasticity);
        physConvexs->SetElementValue(row, 4, &info.Mass);
        physConvexs->SetElementStringValue(row, 5, const_cast<CKSTRING>(info.CollGroup.c_str()));
        physConvexs->SetElementValue(row, 6, &info.Frozen);
        physConvexs->SetElementValue(row, 7, &info.EnableColl);
        physConvexs->SetElementValue(row, 8, &info.MassCenter);
        physConvexs->SetElementValue(row, 9, &info.LinearDamp);
        physConvexs->SetElementValue(row, 10, &info.RotDamp);

        phGroups->AddRow();
        row = phGroups->GetRowCount() - 1;
        phGroups->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.Name.c_str()));
        int activation = 2, reset = 2;
        phGroups->SetElementValue(row, 2, &activation);
        phGroups->SetElementValue(row, 3, &reset);
    }

    for (ModulBallInfo &info : m_ModulBalls) {
        info.Applied = true;
        physBalls->AddRow();
        int row = physBalls->GetRowCount() - 1;
        physBalls->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.Name.c_str()));
        physBalls->SetElementValue(row, 1, &info.Fixed);
        physBalls->SetElementValue(row, 2, &info.Friction);
        physBalls->SetElementValue(row, 3, &info.Elasticity);
        physBalls->SetElementValue(row, 4, &info.Mass);
        physBalls->SetElementStringValue(row, 5, const_cast<CKSTRING>(info.CollGroup.c_str()));
        physBalls->SetElementValue(row, 6, &info.Frozen);
        physBalls->SetElementValue(row, 7, &info.EnableColl);
        physBalls->SetElementValue(row, 8, &info.MassCenter);
        physBalls->SetElementValue(row, 9, &info.LinearDamp);
        physBalls->SetElementValue(row, 10, &info.RotDamp);
        physBalls->SetElementValue(row, 11, &info.Radius);

        phGroups->AddRow();
        row = phGroups->GetRowCount() - 1;
        phGroups->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.Name.c_str()));
        int activation = 3, reset = 2;
        phGroups->SetElementValue(row, 2, &activation);
        phGroups->SetElementValue(row, 3, &reset);
    }

    m_Context.SetIC(phGroups);

    m_Logger.Info("New Modul & Floor Types Registered");
}

void GameplayTypeRegistry::OnLoadSounds() {
    CKContext *context = m_Context.GetCKContext();
    if (!context)
        return;
    CKDataArray *ballSound = FindObject<CKDataArray>(context, "BallSound", CKCID_DATAARRAY);
    if (!ballSound) {
        m_Logger.Error("Cannot register ball sounds: BallSound is missing");
        return;
    }

    for (BallTypeInfo &info : m_BallTypes) {
        info.Applied = true;
        std::string roll = "Roll_" + info.Name;
        std::string hit = "Hit_" + info.Name;

        ballSound->AddRow();
        int row = ballSound->GetRowCount() - 1;
        ballSound->SetElementStringValue(row, 0, const_cast<CKSTRING>(info.ObjName.c_str()));
        ballSound->SetElementStringValue(row, 1, const_cast<CKSTRING>((roll + "_Stone").c_str()));
        ballSound->SetElementStringValue(row, 2, const_cast<CKSTRING>((roll + "_Wood").c_str()));
        ballSound->SetElementStringValue(row, 3, const_cast<CKSTRING>((roll + "_Metal").c_str()));
        ballSound->SetElementStringValue(row, 4, const_cast<CKSTRING>((hit + "_Stone").c_str()));
        ballSound->SetElementStringValue(row, 5, const_cast<CKSTRING>((hit + "_Wood").c_str()));
        ballSound->SetElementStringValue(row, 6, const_cast<CKSTRING>((hit + "_Metal").c_str()));
        ballSound->SetElementStringValue(row, 7, const_cast<CKSTRING>((hit + "_Dome").c_str()));
    }

    m_Logger.Info("New Ball Sounds Registered");
}

void GameplayTypeRegistry::InstallBallBehaviorPatch() {
    if (!m_BallPatchPending || !m_Behavior ||
        !m_GameplayScript.Domain || !m_EventHandler.Domain)
        return;

    if (m_BallPatch) {
        auto closed = m_BallPatch.Close();
        if (!closed) {
            m_Logger.Error("Cannot replace the new-ball Behavior Patch: %s",
                           closed.GetStatus().Message.empty() ? "the previous Patch could not be restored"
                                                              : closed.GetStatus().Message.c_str());
            m_BallPatchPending = false;
            return;
        }
        if (closed.Value() == Behavior::CloseState::Closing)
            return;
    }

    if (m_BallTypes.empty()) {
        m_BallPatchPending = false;
        return;
    }

    std::vector<BallBehavior> balls;
    balls.reserve(m_BallTypes.size());
    for (const BallTypeInfo &info : m_BallTypes) {
        if (!info.BallObj || !info.Reset) {
            m_Logger.Error("Cannot author the new-ball graphs before ball type %s is loaded",
                           info.Name.c_str());
            m_BallPatchPending = false;
            return;
        }
        auto ball = m_Behavior.Reference(info.BallObj);
        auto reset = m_Behavior.Reference(info.Reset);
        if (!ball || !reset) {
            const Behavior::Status &status = !ball ? ball.GetStatus() : reset.GetStatus();
            m_Logger.Error("Cannot identify the objects for ball type %s: %s",
                           info.Name.c_str(),
                           status.Message.empty() ? "object reference creation failed"
                                                  : status.Message.c_str());
            m_BallPatchPending = false;
            return;
        }
        balls.push_back(
            {info, ball.Value(), reset.Value(),
             "__BML_NewBall_Used_" + info.Id});
    }

    auto eventGraph = m_Behavior.Inspect(m_EventHandler);
    auto gameplayGraph = m_Behavior.Inspect(m_GameplayScript);
    if (!eventGraph || !gameplayGraph) {
        const Behavior::Status &status = !eventGraph
            ? eventGraph.GetStatus() : gameplayGraph.GetStatus();
        m_Logger.Error("Cannot inspect the ball gameplay graphs: %s",
                       status.Message.empty() ? "graph inspection failed"
                                              : status.Message.c_str());
        m_BallPatchPending = false;
        return;
    }

    CKContext *context = m_Context.GetCKContext();
    CKAttributeManager *attributes = context ? context->GetAttributeManager() : nullptr;
    const CKAttributeType trafoType = attributes
        ? attributes->GetAttributeTypeByName("TrafoType") : -1;
    if (trafoType < 0) {
        m_Logger.Error("Cannot author the new-ball graphs: TrafoType is unavailable");
        m_BallPatchPending = false;
        return;
    }

    Behavior::Edit eventEdit;
    Behavior::Edit gameplayEdit;
    BuildEventHandlerEdit(m_Behavior, balls, eventEdit);
    auto gameplayBuilt = BuildGameplayEdit(
        m_Behavior, trafoType, balls, gameplayEdit);
    if (!gameplayBuilt) {
        m_Logger.Error("Cannot describe the new-ball graph changes: %s",
                       gameplayBuilt.GetStatus().Message.empty()
                           ? "Behavior block construction failed"
                           : gameplayBuilt.GetStatus().Message.c_str());
        m_BallPatchPending = false;
        return;
    }

    auto applied = m_Behavior.Apply(
        "New ball types",
        Behavior::On(eventGraph.Value(), eventEdit),
        Behavior::On(gameplayGraph.Value(), gameplayEdit));
    if (!applied) {
        m_Logger.Error("Cannot apply the new-ball graph changes: %s",
                       applied.GetStatus().Message.empty() ? "the Patch was rejected"
                                                           : applied.GetStatus().Message.c_str());
        m_BallPatchPending = false;
        return;
    }

    m_BallPatch = std::move(applied).Value();
    m_BallPatchPending = false;
    m_Logger.Info("Applied the new-ball Behavior Patch");
}

bool GameplayTypeRegistry::CloseBallBehaviorPatch(const char *operation) {
    if (!m_BallPatch)
        return true;

    auto closed = m_BallPatch.Close();
    if (!closed) {
        m_Logger.Error("Cannot restore the new-ball Behavior Patch during %s: %s",
                       operation ? operation : "cleanup",
                       closed.GetStatus().Message.empty() ? "the Patch could not be closed"
                                                          : closed.GetStatus().Message.c_str());
        return false;
    }
    return closed.Value() == Behavior::CloseState::Closed;
}

} // namespace BML
