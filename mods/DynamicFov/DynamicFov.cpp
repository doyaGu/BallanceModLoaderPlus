#include "DynamicFov.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace {
bool ResourceIs(std::string_view path, std::string_view expected) {
    if (path.size() != expected.size())
        return false;
    for (size_t i = 0; i < path.size(); ++i) {
        char a = path[i] == '\\' ? '/' : path[i];
        char b = expected[i] == '\\' ? '/' : expected[i];
        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (b >= 'A' && b <= 'Z')
            b += 32;
        if (a != b)
            return false;
    }
    return true;
}
} // namespace

BML_DEFINE_MOD(DynamicFov, {
    .Id = "DynamicFov",
    .Name = "Dynamic Fov",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo",
    .Description = "Dynamically adjust camera fov according to ball speed.",
    .MinimumLoaderVersion = BML_VERSION,
})

void DynamicFov::OnLoad(const BML::Context &ctx) {
    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("Misc", "Miscellaneous");
    m_Enabled = cfg.Bool("Misc", "Enable", false, "Enable Dynamic Fov");

    auto events = ctx.Events();
    const auto leaveLevel = [this](const BML::Context &c) { RestoreFov(c); };
    (void)events.OnPreResetLevel(leaveLevel);
    (void)events.OnPreExitLevel(leaveLevel);
    (void)events.OnPreNextLevel(leaveLevel);
    (void)events.OnPreEndLevel(leaveLevel);
    (void)events.OnDead(leaveLevel);

    (void)events.OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (ResourceIs(event.Filename, "3D Entities\\Camera.nmo")) {
                RestoreFov(c);
                m_InGameCam = BML::Engine::FindRef<CKTargetCamera>(c, "InGameCam").ValueOr({});
            }
            if (ResourceIs(event.Filename, "3D Entities\\Gameplay.nmo")) {
                RestoreFov(c);
                m_CurLevel = BML::Engine::FindRef<CKDataArray>(c, "CurrentLevel").ValueOr({});
            }
        });

    (void)events.OnLoadScript(
        [this](const BML::Context &c, const BML::Mod::LoadScriptEvent &event) {
            auto borrowed = BML::Engine::BorrowObject<CKBehavior>(c, event.Script);
            if (!borrowed)
                return;
            auto *script = borrowed.Value();
            if (!script->GetName() || std::strcmp(script->GetName(), "Gameplay_Ingame") != 0)
                return;

            if (!m_Behaviors) {
                auto opened = BML::Behavior::Session::Open(c);
                if (!opened) {
                    c.Log().Warn("Failed to open Behavior session for DynamicFov: " +
                                 opened.GetStatus().Message);
                    return;
                }
                m_Behaviors = std::move(opened).Value();
            }

            RestoreFov(c);
            m_BallMgrTap = {};
            m_IngameNode.Reset();
            m_DynamicPosNode.Reset();

            auto graph = m_Behaviors.Inspect(event.Script);
            if (!graph) {
                c.Log().Warn("Failed to inspect Gameplay_Ingame for DynamicFov: " +
                             graph.GetStatus().Message);
                return;
            }
            m_IngameNode = BML::Behavior::LiveNode::FromScript(event.Script);

            if (auto ballMgr = graph->FindFirst("BallManager")) {
                BML::Behavior::Edit edit;
                auto root = edit.Root();
                auto bm = root.Use(*ballMgr);
                root.Tap(bm.Out(0), BML::Behavior::Hook([this, c](const BML::Behavior::HookEvent &) {
                    SetInactive(c);
                    return BML::Behavior::HookResult::Ok;
                }));
                auto submitted = m_Behaviors.Apply(
                    "DynamicFov.BallManager",
                    BML::Behavior::EditOwnership::Submission,
                    BML::Behavior::On(*graph, edit));
                if (submitted) {
                    m_BallMgrTap = std::move(submitted).Value();
                } else {
                    c.Log().Warn("Failed to tap BallManager in DynamicFov: " +
                                 submitted.GetStatus().Message);
                }
            }

            if (auto init = graph->FindFirst("Init Ingame")) {
                if (auto dyn = graph->FindNext(*init, "TT Set Dynamic Position"))
                    m_DynamicPosNode = dyn->Live();
            }
        });

    (void)events.OnConfigChanged(
        [this](const BML::Context &c, const BML::Mod::ConfigEvent &event) {
            if (event.Category == "Misc" && event.Key == "Enable" && !m_Enabled.Get())
                RestoreFov(c);
        });
}

void DynamicFov::RestoreFov(const BML::Context &ctx) {
    if (m_AdjustedFov) {
        if (auto *cam = BML::Engine::Borrow(ctx, m_InGameCam).ValueOr(nullptr)) {
            const auto rc = BML::Engine::BorrowRenderContext(ctx);
            if (rc && rc.Value()->GetHeight() > 0)
                m_BaselineFov = 0.75f * rc.Value()->GetWidth() / rc.Value()->GetHeight();
            cam->SetFov(m_BaselineFov);
        }
    }
    m_AdjustedFov = false;
    m_IsActive = false;
    m_WasPaused = false;
}

void DynamicFov::OnProcess(const BML::Context &ctx) {
    auto *inGameCam = BML::Engine::Borrow(ctx, m_InGameCam).ValueOr(nullptr);
    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    if (!m_Behaviors || !m_IngameNode || !m_DynamicPosNode || !inGameCam || !curLevel ||
        !m_Enabled.Get() ||
        BML::Engine::TryFind<CK3dObject>(ctx, "PS_FourFlames_01_Dual")) {
        RestoreFov(ctx);
        return;
    }

    const auto ingameActive = m_IngameNode.IsActive(m_Behaviors);
    const auto dynState = m_DynamicPosNode.ReadState(
        m_Behaviors, BML::Behavior::SlotKind::Out, 1);
    if (!ingameActive || !dynState) {
        RestoreFov(ctx);
        return;
    }
    if (ingameActive.Value() && dynState->Active && !dynState->QuerySlotActive) {
        auto *ball = CK3dObject::Cast(curLevel->GetElementObject(0, 1));
        if (ball != nullptr) {
            auto rcResult = BML::Engine::BorrowRenderContext(ctx);
            if (!rcResult || rcResult.Value()->GetHeight() <= 0)
                return;
            VxVector position;
            ball->GetPosition(&position);
            CKRenderContext *rc = rcResult.Value();
            m_BaselineFov = 0.75f * rc->GetWidth() / rc->GetHeight();

            if (!m_IsActive) {
                m_LastPos = position;
                inGameCam->SetFov(m_BaselineFov);
            } else {
                auto *engine = BML::Engine::BorrowContext(ctx).ValueOr(nullptr);
                auto *time = engine ? engine->GetTimeManager() : nullptr;
                float delta = time ? time->GetLastDeltaTime() : 0.0f;
                if (delta > 0.0f) {
                    float speed = (position - m_LastPos).Magnitude() / delta * 6;
                    float newfov = (0.75f + speed) * rc->GetWidth() / rc->GetHeight();
                    newfov = (std::min)(newfov, PI / 2);
                    float curfov = inGameCam->GetFov();
                    inGameCam->SetFov(
                        (newfov - curfov) * (std::min)(delta, 20.0f) / 1000 + curfov);
                }
            }

            m_AdjustedFov = true;
            m_IsActive = true;
            m_LastPos = position;
        } else {
            m_IsActive = false;
        }
    } else if (!m_WasPaused) {
        m_IsActive = false;
    }

    m_WasPaused = ctx.Gameplay().IsPaused();
}
