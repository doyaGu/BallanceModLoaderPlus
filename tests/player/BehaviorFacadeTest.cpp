#include <BML/ScriptHelper.h>
#include <BML/ExecuteBB.h>
#include <BML/BB/Objects.hpp>
#include <charconv>
#include <vector>
#include <BML/Guids/TT_ParticleSystems_RT.h>
#include <BML/BB/Logics.hpp>
#include <algorithm>
#include <cstring>
#include <BML/Behavior.hpp>
#include <BML/IMod.h>
#include <BML/IBML.h>
#include <BML/ILogger.h>
#include "PlayerProbe.h"

namespace {
using BML::PlayerTest::ProbeReport;

class BehaviorFacadeTest final : public IMod {
public:
    explicit BehaviorFacadeTest(IBML *bml) : IMod(bml) { AddDependency("BML"); }

    const char *GetID() override { return "BehaviorFacadeTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return GetID(); }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override { return "Exercises the public Behavior API in CK2"; }
    DECLARE_BML_VERSION;

    void OnLoad() override { ProbeReport::Reset(); }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        if (++m_Frames > 180) {
            ProbeReport::Fail("timeout");
            return;
        }
        BML::Context ctx(this);
        auto *level = m_BML->GetCKContext()->GetCurrentLevel();
        auto owner = level ? ctx.Reference(level->GetID()).ValueOr({}) : BML_ObjectRef{};
        if (!ctx.Handle() || !owner.Domain) {
            ProbeReport::Fail("context");
            return;
        }
        const char *result = Step(ctx, ctx.Behavior().WithOwner(owner), owner);
        if (!result)
            return;
        GetLogger()->Info("BehaviorFacadeTest: %s", result);
        if (std::string_view(result) == "complete")
            ProbeReport::Pass(result);
        else
            ProbeReport::Fail(result);
    }

private:
    int m_Frames = 0;
    std::vector<CKBehavior *> m_GameplayScripts;

    void OnLoadScript(const char *, CKBehavior *script) override {
        const char *name = script ? script->GetName() : nullptr;
        if (!name || (std::strcmp(name,
                    "P_Extra_Life_Particle_Blob Script") != 0 &&
                      std::strcmp(name,
                    "P_Extra_Life_Particle_Fizz Script") != 0))
            return;
        if (std::find(m_GameplayScripts.begin(), m_GameplayScripts.end(),
                      script) == m_GameplayScripts.end())
            m_GameplayScripts.push_back(script);
    }

    bool CheckLoadNames(BML::Context ctx) {
        BML::BB::LoadOptions options;
        options.File = "3D Entities\\PH\\P_Box.nmo";
        // CK may reuse the mesh and materials from the current level.
        options.MasterName = "P_Box_MF";
        options.Rename = true;
        options.AddToScene = false;
        auto *ck = m_BML->GetCKContext();
        uint64_t last = 0;
        auto check = [&](CKObject *object) {
            if (!object || !object->GetName())
                return false;
            constexpr std::string_view prefix = "P_Box_MF_BMLLoad_";
            std::string_view name(object->GetName());
            if (!name.starts_with(prefix))
                return false;
            name.remove_prefix(prefix.size());
            uint64_t suffix{};
            auto parsed = std::from_chars(name.data(), name.data() + name.size(), suffix);
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() ||
                !suffix || (last && suffix != last + 1))
                return false;
            last = suffix;
            return true;
        };
        // A script may already have loaded this file. Check the sequence
        // without assuming that the first suffix is one.
        for (int i = 0; i < 2; ++i) {
            auto result = ctx.Behavior().Call(BML::BB::LoadObject(options));
            if (!result || result->Objects.empty() ||
                !check(ck->GetObject(ctx.Resolve(result->MainObject).ValueOr(0))))
                return false;
            auto legacy = ExecuteBB::ObjectLoad(options.File.c_str(), true,
                                                options.MasterName.c_str(), CKCID_3DOBJECT, false);
            if (!legacy.first || !check(legacy.second))
                return false;
            auto [array, master] = ExecuteBB::ObjectLoad(options.File.c_str(), false,
                                                        options.MasterName.c_str(), CKCID_3DOBJECT, false);
            if (!array || !master || !master->GetName() || options.MasterName != master->GetName())
                return false;
            std::vector<CK_ID> ids(array->Begin(), array->End());
            if (std::find(ids.begin(), ids.end(), master->GetID()) == ids.end())
                return false;
            // A managed load must not retire the legacy array or consume a suffix with rename off.
            auto plain = options;
            plain.Rename = false;
            if (!ctx.Behavior().Call(BML::BB::LoadObject(plain)) ||
                !std::equal(ids.begin(), ids.end(), array->Begin(), array->End()))
                return false;
        }
        return true;
    }

    bool Overclock() const {
        auto child = [](CKBehavior *graph, const char *name) {
            return graph ? ScriptHelper::FindFirstBB(graph, name) : nullptr;
        };
        auto *manager = child(m_BML->GetScriptByName("Gameplay_Ingame"), "BallManager");
        auto *off = child(manager, "Deactivate Ball");
        auto *pieces = child(off, "reset Ballpieces");
        auto *on = child(manager, "New Ball");
        auto *spawn = child(on, "physicalize new Ball");
        auto *energy = m_BML->GetScriptByName("Gameplay_Energy");
        auto *delay = child(energy, "Delayer");
        if (!pieces || !spawn || !delay)
            return false;
        auto *edge = ScriptHelper::FindNextLink(off, pieces);
        auto *after = ScriptHelper::FindNextLink(energy, delay);
        auto incoming = [](CKBehavior *graph, CKBehaviorIO *port) {
            int count = 0;
            for (int i = 0; i < graph->GetSubBehaviorLinkCount(); ++i)
                if (graph->GetSubBehaviorLink(i)->GetOutBehaviorIO() == port)
                    ++count;
            return count;
        };
        auto *target = edge ? edge->GetOutBehaviorIO() : nullptr;
        return target && target->GetOwner()->GetInputCount() > 1 &&
               target->GetOwner()->GetInput(1) == target && incoming(on, spawn->GetInput(0)) >= 2 &&
               after && !ScriptHelper::FindPreviousLink(energy, delay) &&
               incoming(energy, after->GetOutBehaviorIO()) >= 2;
    }

    const char *Step(BML::Context ctx, BML::BehaviorService api, BML_ObjectRef owner) {
        auto root = [&](CKBehavior *script) {
            return script ? api.Inspect(ctx.Reference(script->GetID()).ValueOr({})).ValueOr({})
                          : BML::GraphSnapshot{};
        };
        if (m_GameplayScripts.size() != 2)
            return "life-scripts";
        const CKGUID emitterType = TT_PARTICLESYSTEMS_RT_SPHERICALPARTICLESYSTEM;
        for (auto *script : m_GameplayScripts) {
            auto emitter = root(script).FindUnique("SphericalParticleSystem",
                BML::Guid{emitterType.d1, emitterType.d2}).ValueOr({});
            auto mode = emitter.Pin("Real-Time Mode").DirectSource();
            auto delta = emitter.Pin("DeltaTime").RealSource();
            if (!mode.Get<bool>().ValueOr(false) || delta.Get<float>().ValueOr(0) != 20.f)
                return "life-values";
        }
        auto level = root(m_BML->GetScriptByName("Levelinit_build"));
        auto mapping = level.FindUnique("set Mapping and Textures").ValueOr({}).Inspect().ValueOr({});
        auto lantern = mapping.FindUnique("Set Mat Laterne").ValueOr({}).Inspect().ValueOr({});
        auto alpha = lantern.FindUnique("Set Alpha Test").ValueOr({}).Pin(0).RealSource();
        if (!alpha.Get<bool>().ValueOr(false))
            return "lantern";
        if (!Overclock())
            return "overclock";

        BML::Graph graph("BehaviorProbe");
        auto entry = graph.AddInput("Start");
        auto exit = graph.AddOutput("Done");
        auto node = graph.Add(BML::BB::PerSecond(1.f));
        graph.Flow(entry, node.In(0));
        graph.Flow(node.Out(0), exit);
        graph.Push(node.Pout(0), graph.AddPout("Scaled", BML_BehaviorFloatType()));
        auto outputs = api.Call(graph);
        if (!outputs || !outputs->IsActive("Done") || !outputs->Get<float>("Scaled"))
            return "graph-call";

        auto script = api.CreateScript(graph);
        if (!script)
            return "create-script";
        auto game = script->Inspect();
        if (!game || game->Nodes().size() != 1 || game->Links().size() != 2)
            return "script-inspection";
        auto invalid = game->Edit();
        auto cycle = invalid.CreateHook("Cycle", 1, 1, [](BML::HookContext &) {});
        invalid.Flow(cycle.Out(0), cycle.In(0));
        if (api.Commit(invalid) || script->Inspect().ValueOr({}).Nodes().size() != 1)
            return "rollback";
        auto edit = script->Inspect().ValueOr({}).Edit();
        auto mark = edit.CreateHook("Marker", 1, 2, [](BML::HookContext &frame) {
            (void)frame.ActivateAllOutputs();
        });
        auto count = edit.AddLocal("Counter", 3, BML::Access::ReadWrite);
        auto patch = api.Commit(edit);
        if (!patch)
            return "patch";
        auto marker = patch->Resolve(mark).ValueOr({});
        auto counter = patch->Resolve(count).ValueOr({});
        if (!marker.IsValid() || counter.Get<int>().ValueOr(0) != 3 ||
            !counter.Set(6) || counter.Get<int>().ValueOr(0) != 6)
            return "bindings";
        auto current = script->Inspect();
        if (!current)
            return "inspect-patch";
        auto next = current->Edit();
        auto replacement = next.AddLocal("Replacement", 7, BML::Access::ReadOnly);
        if (!patch->Replace(next) || marker.IsValid() || counter.IsValid())
            return "replace";
        auto live = patch->Resolve(replacement).ValueOr({});
        if (live.Get<int>().ValueOr(0) != 7 || live.Set(9) ||
            !patch->Close() || live.IsValid() || patch->IsValid())
            return "retire";
        if (!script->Close() || script->IsValid())
            return "close-script";
        return CheckLoadNames(ctx) ? "complete" : "object-load-names";
    }
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()

BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) {
    return new BehaviorFacadeTest(bml);
}

BML_MOD_ENTRY(void) BMLExit(IMod *mod) {
    delete mod;
}
