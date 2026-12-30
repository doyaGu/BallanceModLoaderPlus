#include "BehaviorRuntimeSemantics.h"
#include "BehaviorLifecycleFixtureApi.h"

#include <BML/Behavior.hpp>
#include <BML/BB/Physics.hpp>
#include <BML/BB/Logics.hpp>
#include <BML/Gui/Label.h>
#include <BML/IMod.h>
#include <Windows.h>
#include <BML/BB/Messages.hpp>
#include <chrono>
#include <cmath>
#include <stdexcept>

class BehaviorRuntimeSemantics::Impl {
public:
    Impl(IMod *mod, CK3dObject *owner)
        : ctx(mod), body(owner), ref(ctx.Reference(body->GetID()).ValueOr({})),
          api(ctx.Behavior().WithOwner(ref)) {}

    ~Impl() {
        if (physical) {
            (void)api.Call(BML::BB::ClearForce(ref));
            (void)api.Call(BML::BB::Unphysicalize(ref));
        }
    }

    void Fail(const char *why) {
        result.Detail = why;
        done = true;
    }

    void Advance(int frame) {
        if (frame == 1) {
            auto module = GetModuleHandleA("BehaviorLifecycleFixture.dll");
            if (!module)
                return Fail("lifecycle-fixture");
            auto reset = reinterpret_cast<BMLLifecycleFixtureResetTraceFn>(
                GetProcAddress(module, "BMLLifecycleFixtureResetTrace"));
            auto continuation = reinterpret_cast<BMLLifecycleFixtureSetContinuationFn>(
                GetProcAddress(module, "BMLLifecycleFixtureSetContinuation"));
            trace = reinterpret_cast<BMLLifecycleFixtureReadTraceFn>(
                GetProcAddress(module, "BMLLifecycleFixtureReadTrace"));
            if (!reset || !continuation || !trace)
                return Fail("lifecycle-exports");
            reset();
            continuation(2);
            auto id = BML_LIFECYCLE_FIXTURE_GUID;
            auto block = BML::Block({id.d1, id.d2}).Setting("Value", 17).Pin("Source", 4);
            auto task = api.Start(block, [this](const BML::Outputs &out) {
                if (out.IsActive("Out"))
                    ++observed;
            });
            if (!task || task->IsFinished())
                return Fail("start");
            running = task.Take();
            return;
        }
        if (!result.LifecyclePassed) {
            if (!running.IsFinished()) {
                if (frame > 60)
                    Fail("continuation-timeout");
                return;
            }
            BMLLifecycleFixtureTrace state{};
            state.Size = sizeof state;
            if (!trace(&state) || state.RunCount != 3 || observed != 3 ||
                running.State() != BML::TaskState::Succeeded || !running.GetResult() ||
                !running.GetResult()->IsActive("Out") || !state.SettingsEditedCount)
                return Fail("continuation");
            result.LifecyclePassed = true;
            auto scaled = BML::BB::PerSecond(2.f);
            auto invoked = api.Call(scaled);
            auto created = api.Spawn(scaled);
            if (!invoked || !created)
                return Fail("spawn");
            instance = created.Take();
            auto registration = instance.OnOutput([this](const BML::Outputs &out) {
                if (out.IsActive(0))
                    ++pulses;
            });
            if (!registration || !instance.Pin(0).Set(3.f) || !instance.Activate() ||
                !instance.Activate() || pulses)
                return Fail("activate");
            return;
        }
        if (!physical) {
            if (!pulses) {
                if (frame > 90)
                    Fail("activation-timeout");
                return;
            }
            auto weak = instance.Ref();
            auto pin = weak.Pin(0);
            if (pulses != 1 || !weak.Lock() || !instance.Close() || pin.IsValid() || weak.Lock())
                return Fail("instance-retirement");
            if (!CheckGraph())
                return Fail("graph");
            if (!api.Call(BML::BB::SendMessage("BML_Player_BehaviorProbe", ref)))
                return Fail("message");
            result.MessagePassed = true;
            BML::BB::PhysicsOptions options;
            options.EnableCollision = false;
            if (!api.Call(BML::BB::Physicalize(ref, BML::BB::Sphere(2.f), options)))
                return Fail("physicalize");
            physical = true;
            BML::BB::ForceOptions force;
            force.Direction.x = 1;
            force.Magnitude = 1000.f;
            if (!api.Call(BML::BB::SetForce(ref, force)))
                return Fail("set-force");
            label = std::make_unique<BGui::Label>("__BML_Runtime_Label");
            label->SetPosition({.04f, .55f});
            label->SetSize({.88f, .25f});
            label->SetFont(ExecuteBB::GAMEFONT_01);
            label->SetText("BEHAVIOR  CALL  START  SPAWN");
            label->SetVisible(true);
            if (!label->GetText() || std::strcmp(label->GetText(), "BEHAVIOR  CALL  START  SPAWN"))
                return Fail("text");
            displayed = std::chrono::steady_clock::now();
        }
        label->Process();
        result.VisualPassed = true;
        if (std::chrono::steady_clock::now() - displayed < std::chrono::milliseconds(1500))
            return;
        VxVector position;
        body->GetPosition(&position);
        if (!(std::abs(position.x) > 0.001f) || !api.Call(BML::BB::ClearForce(ref)) ||
            !api.Call(BML::BB::Unphysicalize(ref)))
            return Fail("physics-motion");
        physical = false;
        result.PhysicsForcePassed = true;
        result.Passed = true;
        result.Detail = "complete";
        done = true;
    }

    bool CheckGraph() {
        BML::Graph graph("BehaviorRuntime");
        auto in = graph.AddInput("Enter");
        auto out = graph.AddOutput("Leave");
        auto scale = graph.Add(BML::BB::PerSecond(1.f));
        graph.Flow(in, scale.In(0));
        graph.Flow(scale.Out(0), out);
        auto script = api.CreateScript(graph);
        if (!script)
            return false;
        auto original = script->Inspect();
        if (!original || original->Nodes().size() != 1)
            return false;
        auto node = original->Nodes().front();
        auto source = node.Pin(0).RealSource();
        if (!source.IsValid() || source.Get<float>().ValueOr(0) != 1.f)
            return false;
        result.RelationsPassed = true;
        auto edit = original->Edit();
        int failed = 0, passed = 0;
        edit.HookAfter(node, [&](BML::HookContext &) {
            ++failed;
            throw std::runtime_error("intentional hook fault");
        });
        edit.HookAfter(node, [&](BML::HookContext &hook) {
            if (!hook.IsSkipped())
                ++passed;
        });
        auto patch = api.Commit(edit);
        if (!patch || !patch->IsValid() || !body->GetScriptCount())
            return false;
        auto *root = body->GetScript(0);
        for (int i = 0; i < 2; ++i) {
            root->ActivateInput(0, TRUE);
            root->Activate(TRUE, FALSE);
            root->Execute(body->GetCKContext()->m_BehaviorContext.DeltaTime);
        }
        result.HookErrorPassed = failed == 1 && passed == 2;
        result.AdditiveEditPassed = patch->Close() && root->GetSubBehaviorCount() == 1 &&
                                    root->GetSubBehaviorLinkCount() == 2;
        return script->Close() && result.HookErrorPassed && result.AdditiveEditPassed;
    }

    BehaviorRuntimeSemanticsResult result;
    BML::Context ctx;
    CK3dObject *body;
    BML_ObjectRef ref;
    BML::BehaviorService api;
    BML::Task running;
    BML::Instance instance;
    BMLLifecycleFixtureReadTraceFn trace = nullptr;
    std::unique_ptr<BGui::Label> label;
    std::chrono::steady_clock::time_point displayed;
    int observed = 0, pulses = 0;
    bool physical = false, done = false;
};

BehaviorRuntimeSemantics::BehaviorRuntimeSemantics(IMod *mod, CK3dObject *owner)
    : m_Impl(std::make_unique<Impl>(mod, owner)) {}

BehaviorRuntimeSemantics::~BehaviorRuntimeSemantics() = default;
void BehaviorRuntimeSemantics::Advance(int frame) { m_Impl->Advance(frame); }
bool BehaviorRuntimeSemantics::Done() const { return m_Impl->done; }
bool BehaviorRuntimeSemantics::VisualReady() const { return m_Impl->result.VisualPassed; }
BehaviorRuntimeSemanticsResult BehaviorRuntimeSemantics::Result() const { return m_Impl->result; }
