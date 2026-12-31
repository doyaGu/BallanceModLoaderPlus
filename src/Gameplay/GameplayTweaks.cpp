#include "Gameplay/GameplayTweaks.h"

#include <cstring>
#include <utility>

#include "BML/Guids/TT_ParticleSystems_RT.h"
#include "Behavior/Calls.h"
#include "Behavior/World.h"
#include "Gameplay/ScriptTarget.h"
#include "Loader/ModContext.h"
#include "Config/Config.h"
#include "Logging/Logger.h"

namespace {
using namespace BML;
using namespace BML::GameScript;

Result<Patch> Overclock(const BehaviorService &b, const GraphSnapshot &ingame,
                        const GraphSnapshot &energy) {
    auto manager = Child(ingame, "BallManager");
    auto deactivate = Child(manager, "Deactivate Ball");
    auto spawn = Child(manager, "New Ball");
    auto pieces = deactivate.FindUnique("reset Ballpieces").ValueOr({});
    auto leaving = deactivate.NextLink(pieces);
    auto unphysicalize = pieces;
    for (int i = 0; i < 3; ++i)
        unphysicalize = deactivate.Next(unphysicalize).ValueOr({});
    auto physicalize = spawn.FindUnique("physicalize new Ball").ValueOr({});
    auto prior = physicalize;
    for (int i = 0; i < 3; ++i)
        prior = spawn.Previous(prior).ValueOr({});
    auto entering = spawn.PreviousLink(prior);
    auto delay = energy.FindFirst("Delayer").ValueOr({});
    auto beforeDelay = energy.PreviousLink(delay);
    auto afterDelay = energy.NextLink(delay);
    if (!leaving || !unphysicalize.IsValid() || !entering || !beforeDelay || !afterDelay)
        return Result<Patch>::Failure(BML_ERROR_NOT_FOUND);

    auto remove = deactivate.Edit(), add = spawn.Edit(), life = energy.Edit();
    remove.Reconnect(*leaving, leaving->From(), unphysicalize.In(1));
    add.Reconnect(*entering, entering->From(), physicalize.In(0));
    life.Reconnect(*beforeDelay, beforeDelay->From(), afterDelay->To());
    return b.Commit({remove, add, life}, "Overclock");
}
} // namespace

void GameplayTweaks::InitConfig(::IConfig &config) {
    m_LanternAlphaTest = config.GetProperty("Tweak", "LanternAlphaTest");
    m_FixLifeBall = config.GetProperty("Tweak", "FixLifeBallFreeze");
    m_Overclock = config.GetProperty("Tweak", "Overclock");

    config.SetCategoryComment("Tweak", "Tweak Settings");
    m_LanternAlphaTest->SetComment(
        "Enable alpha test for lantern material, this option can increase FPS");
    m_LanternAlphaTest->SetDefaultBoolean(true);
    m_FixLifeBall->SetComment(
        "Game won't freeze when picking up life balls");
    m_FixLifeBall->SetDefaultBoolean(true);
    m_Overclock->SetComment("Remove delay of spawn / respawn");
    m_Overclock->SetDefaultBoolean(false);
}

bool GameplayTweaks::OnModifyConfig(const char *category, const char *key, ::IProperty *property) {
    if (!property || std::strcmp(category ? category : "", "Tweak") != 0)
        return false;
    if (property == m_LanternAlphaTest &&
        std::strcmp(key ? key : "", "LanternAlphaTest") == 0) {
        ApplyLanternAlphaTest(property->GetBoolean());
        return true;
    }
    if ((property == m_Overclock && !std::strcmp(key ? key : "", "Overclock")) ||
        (property == m_FixLifeBall && !std::strcmp(key ? key : "", "FixLifeBallFreeze"))) {
        m_Pending = true;
        OnProcess();
        return true;
    }
    return false;
}

void GameplayTweaks::OnLoad(ModContext &bml, ILogger &logger) {
    m_BML = &bml;
    m_Logger = &logger;
}

void GameplayTweaks::OnLoadScript(CKBehavior *script) {
    if (!m_BML || !script || !script->GetName())
        return;
    auto &refs = m_BML->ObjectRefs();
    std::string_view name(script->GetName());
    if (name == "P_Extra_Life_Particle_Blob Script" || name == "P_Extra_Life_Particle_Fizz Script") {
        for (auto &item : m_LifeBalls)
            if (refs.Resolve(item.script) == script)
                return;
        m_LifeBalls.push_back({refs.Issue(script), {}});
    } else {
        auto *ref = name == "Gameplay_Ingame" ? &m_Ingame :
                    name == "Gameplay_Energy" ? &m_Energy :
                    name == "Levelinit_build" ? &m_Level : nullptr;
        if (!ref || refs.Resolve(*ref) == script)
            return;
        if (ref == &m_Level)
            m_ReplaceLantern = true;
        if (ref == &m_Ingame || ref == &m_Energy)
            m_ReplaceOverclock = true;
        if (!UniqueGameScript(m_BML->GetCKContext(), script)) {
            m_Logger->Warn("Ambiguous gameplay script: %s", script->GetName());
            *ref = {};
        } else {
            *ref = refs.Issue(script);
        }
    }
    m_Pending = true;
    OnProcess();
}

void GameplayTweaks::OnProcess() {
    // Close can defer undo during a hook. Keep the request queued until we can
    // restore the old connections and inspect the surviving graph in one pass.
    if (!m_BML || !m_Pending || !BehaviorRuntime::CanEditNow())
        return;
    m_Pending = false;
    auto b = GraphRuntime::System(m_BML->GetCKContext());
    auto reconcile = [&](Patch &patch, bool enabled, const char *name, auto install) {
        if (patch.IsValid() == enabled)
            return;
        int rc;
        if (!enabled) {
            rc = patch.Close().Code();
        } else {
            auto result = install();
            rc = result.Code();
            if (result)
                patch = result.Take();
        }
        if (GraphRuntime::RestorePending(rc))
            m_Pending = true;
        else if (rc)
            m_Logger->Warn("Cannot %s %s (%d)", enabled ? "apply" : "undo", name, rc);
    };

    if (m_ReplaceLantern) {
        auto closed = m_Lantern.Close();
        m_ReplaceLantern = !closed;
        m_Pending |= GraphRuntime::RestorePending(closed.Code());
    }
    if (!m_ReplaceLantern) {
        auto level = b.Inspect(m_Level);
        reconcile(m_Lantern, bool(level), "lantern alpha test", [&]() -> Result<Patch> {
            auto graph = Child(Child(*level, "set Mapping and Textures"), "Set Mat Laterne");
            auto alpha = graph.FindUnique("Set Alpha Test");
            if (!alpha)
                return Result<Patch>::Failure(alpha.Code());
            auto edit = graph.Edit();
            auto input = alpha->Pin(0);
            auto storage = edit.AddLocal("Lantern Alpha Test", m_LanternAlphaTest->GetBoolean(), Access::ReadWrite);
            edit.Disconnect(input);
            edit.BindTo(storage, input);
            auto patch = b.Commit(edit, "Lantern alpha test");
            if (patch) {
                auto ref = patch->Resolve(storage);
                if (!ref)
                    return Result<Patch>::Failure(ref.Code());
                m_LanternInput = *ref;
            }
            return patch;
        });
    }
    if (m_ReplaceOverclock) {
        auto closed = m_OverclockPatch.Close();
        m_ReplaceOverclock = !closed;
        m_Pending |= GraphRuntime::RestorePending(closed.Code());
    }
    if (!m_ReplaceOverclock) {
        auto ingame = b.Inspect(m_Ingame);
        auto energy = b.Inspect(m_Energy);
        reconcile(m_OverclockPatch, ingame && energy && m_Overclock->GetBoolean(),
                  "Overclock", [&] { return Overclock(b, *ingame, *energy); });
    }

    for (auto it = m_LifeBalls.begin(); it != m_LifeBalls.end();) {
        auto root = b.Inspect(it->script);
        if (!root) {
            it = m_LifeBalls.erase(it);
            continue;
        }
        reconcile(it->patch, m_FixLifeBall->GetBoolean(), "life-ball fix", [&]() -> Result<Patch> {
            auto emitter = root->FindUnique("SphericalParticleSystem",
                Type(TT_PARTICLESYSTEMS_RT_SPHERICALPARTICLESYSTEM));
            if (!emitter)
                return Result<Patch>::Failure(emitter.Code());
            auto edit = root->Edit();
            edit.Set(edit.AppendPin(*emitter, "Real-Time Mode", BML_BehaviorBoolType()), true);
            edit.Set(edit.AppendPin(*emitter, "DeltaTime", BML_BehaviorFloatType()), 20.0f);
            return b.Commit(edit, "Life ball particles");
        });
        ++it;
    }
}

void GameplayTweaks::OnUnload() {
    m_LifeBalls.clear();
    m_OverclockPatch = {};
    m_Lantern = {};
    m_LanternInput = {};
    m_Level = m_Ingame = m_Energy = {};
    m_Pending = m_ReplaceOverclock = false;
    m_Logger = nullptr;
    m_BML = nullptr;
}

void GameplayTweaks::OnExitGame() {
    // The world invalidates its patches. Keep the preferences for the next script loads.
    m_Pending = true;
}

void GameplayTweaks::ApplyLanternAlphaTest(bool enabled) {
    CKMaterial *material = m_BML
        ? m_BML->GetMaterialByName("Laterne_Verlauf") : nullptr;
    if (material) {
        material->EnableAlphaTest(enabled ? TRUE : FALSE);
        material->SetAlphaFunc(VXCMP_GREATEREQUAL);
        material->SetAlphaRef(0);
    }
    if (m_BML && m_Lantern.IsValid()) {
        auto changed = m_LanternInput.Set(enabled);
        if (!changed)
            m_Logger->Warn("Could not update the lantern alpha-test input (%d)", changed.Code());
    }
}
