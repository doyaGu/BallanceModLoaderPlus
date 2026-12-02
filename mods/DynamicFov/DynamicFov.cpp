#include "DynamicFov.h"

#include <BML/ScriptHelper.h>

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

    (void)ctx.Events().OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (ResourceIs(event.Filename, "3D Entities\\Camera.nmo"))
                m_InGameCam = BML::Engine::FindRef<CKTargetCamera>(c, "InGameCam").ValueOr({});
            if (ResourceIs(event.Filename, "3D Entities\\Gameplay.nmo"))
                m_CurLevel = BML::Engine::FindRef<CKDataArray>(c, "CurrentLevel").ValueOr({});
        });

    (void)ctx.Events().OnLoadScript(
        [this](const BML::Context &c, const BML::Mod::LoadScriptEvent &event) {
            auto borrowed = BML::Engine::BorrowObject<CKBehavior>(c, event.Script);
            if (!borrowed)
                return;
            auto *script = borrowed.Value();
            if (!script->GetName() || std::strcmp(script->GetName(), "Gameplay_Ingame") != 0)
                return;

            if (!m_Behaviors)
                m_Behaviors = BML::Behavior::Session::Open(c).Value();
            m_IngameScript = BML::Engine::ObjectRef<CKBehavior>(event.Script);
            CKBehavior *ballMgr = ScriptHelper::FindFirstBB(script, "BallManager");
            auto hook = m_Behaviors.SpawnIn(
                script, BML::Behavior::Hook([this, c](const BML::Behavior::HookEvent &) {
                    SetInactive(c);
                    return BML::Behavior::HookResult::Ok;
                }));
            auto graph = hook.Value().Inspect().Value();
            auto block = BML::Engine::BorrowObject<CKBehavior>(c, graph.Root().Object()).Value();
            ScriptHelper::CreateLink(script, ballMgr, block);
            m_Hooks.push_back(std::move(hook).Value());
            CKBehavior *init = ScriptHelper::FindFirstBB(script, "Init Ingame");
            CKBehavior *dyn = ScriptHelper::FindNextBB(script, init, "TT Set Dynamic Position");
            m_DynamicPos = BML::Engine::ObjectRef<CKBehavior>(
                BML::Engine::ReferenceObject(c, dyn).ValueOr({}));
        });

    (void)ctx.Events().OnConfigChanged(
        [this](const BML::Context &c, const BML::Mod::ConfigEvent &event) {
            if (event.Category == "Misc" && event.Key == "Enable" && !m_Enabled.Get()) {
                auto *cam = BML::Engine::Borrow(c, m_InGameCam).ValueOr(nullptr);
                auto rc = BML::Engine::BorrowRenderContext(c);
                if (cam && rc)
                    cam->SetFov(0.75f * rc.Value()->GetWidth() / rc.Value()->GetHeight());
                m_IsActive = false;
            }
        });
}

void DynamicFov::OnProcess(const BML::Context &ctx) {
    auto *ingameScript = BML::Engine::Borrow(ctx, m_IngameScript).ValueOr(nullptr);
    auto *inGameCam = BML::Engine::Borrow(ctx, m_InGameCam).ValueOr(nullptr);
    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    auto *dynamicPos = BML::Engine::Borrow(ctx, m_DynamicPos).ValueOr(nullptr);
    if (!ingameScript || !inGameCam || !curLevel || !dynamicPos || !m_Enabled.Get())
        return;
    if (BML::Engine::TryFind<CK3dObject>(ctx, "PS_FourFlames_01_Dual") != nullptr)
        return;

    if (ingameScript->IsActive() && dynamicPos->IsActive() && !dynamicPos->IsOutputActive(1)) {
        auto *ball = static_cast<CK3dObject *>(curLevel->GetElementObject(0, 1));
        if (ball != nullptr) {
            VxVector position;
            ball->GetPosition(&position);
            CKRenderContext *rc = BML::Engine::BorrowRenderContext(ctx).Value();

            if (!m_IsActive) {
                m_LastPos = position;
                inGameCam->SetFov(0.75f * rc->GetWidth() / rc->GetHeight());
            } else {
                CKContext *engine = BML::Engine::BorrowContext(ctx).Value();
                float delta = engine->GetTimeManager()->GetLastDeltaTime();
                float speed = (position - m_LastPos).Magnitude() / delta * 6;
                float newfov = (0.75f + speed) * rc->GetWidth() / rc->GetHeight();
                newfov = (std::min)(newfov, PI / 2);
                float curfov = inGameCam->GetFov();
                inGameCam->SetFov((newfov - curfov) * (std::min)(delta, 20.0f) / 1000 + curfov);
            }

            m_IsActive = true;
            m_LastPos = position;
        }
    } else if (!m_WasPaused) {
        m_IsActive = false;
    }

    m_WasPaused = ctx.Gameplay().IsPaused();
}
