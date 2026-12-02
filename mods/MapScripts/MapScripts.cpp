#include "MapScripts.h"

#include <array>
#include <string_view>

namespace {
struct ScriptMapping {
    BML::GameEvent Event;
    std::string_view Name;
};

constexpr std::array<ScriptMapping, 27> kMappings{{
    {BML::GameEvent::PostLoadLevel, "OnPostLoadLevel"},
    {BML::GameEvent::StartLevel, "OnStartLevel"},
    {BML::GameEvent::PreResetLevel, "OnPreResetLevel"},
    {BML::GameEvent::PostResetLevel, "OnPostResetLevel"},
    {BML::GameEvent::PauseLevel, "OnPauseLevel"},
    {BML::GameEvent::UnpauseLevel, "OnUnpauseLevel"},
    {BML::GameEvent::PreExitLevel, "OnPreExitLevel"},
    {BML::GameEvent::PreNextLevel, "OnPreNextLevel"},
    {BML::GameEvent::Dead, "OnDead"},
    {BML::GameEvent::PreEndLevel, "OnPreEndLevel"},
    {BML::GameEvent::PostEndLevel, "OnPostEndLevel"},
    {BML::GameEvent::CounterActive, "OnCounterActive"},
    {BML::GameEvent::CounterInactive, "OnCounterInactive"},
    {BML::GameEvent::BallNavActive, "OnBallNavActive"},
    {BML::GameEvent::BallNavInactive, "OnBallNavInactive"},
    {BML::GameEvent::CamNavActive, "OnCamNavActive"},
    {BML::GameEvent::CamNavInactive, "OnCamNavInactive"},
    {BML::GameEvent::BallOff, "OnBallOff"},
    {BML::GameEvent::PreCheckpointReached, "OnPreCheckpointReached"},
    {BML::GameEvent::PostCheckpointReached, "OnPostCheckpointReached"},
    {BML::GameEvent::LevelFinish, "OnLevelFinish"},
    {BML::GameEvent::GameOver, "OnGameOver"},
    {BML::GameEvent::ExtraPoint, "OnExtraPoint"},
    {BML::GameEvent::PreSubLife, "OnPreSubLife"},
    {BML::GameEvent::PostSubLife, "OnPostSubLife"},
    {BML::GameEvent::PreLifeUp, "OnPreLifeUp"},
    {BML::GameEvent::PostLifeUp, "OnPostLifeUp"},
}};
} // namespace

BML_DEFINE_MOD(MapScripts, {
    .Id = "MapScripts",
    .Name = "Map Scripts",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo",
    .Description = "Activate callback scripts in maps.",
    .MinimumLoaderVersion = BML_VERSION,
})

void MapScripts::OnLoad(const BML::Context &ctx) {
    (void)ctx.Events().OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (!event.IsMap)
                return;
            for (const auto &entry : kMappings) {
                std::string behaviorName = "BML_";
                behaviorName.append(entry.Name);
                m_MapScripts.insert_or_assign(
                    std::string(entry.Name),
                    BML::Engine::FindRef<CKBehavior>(c, behaviorName).ValueOr({}));
            }
        });

    (void)ctx.Events().OnAnyGameEvent([this](const BML::Context &c, BML::GameEvent event) {
        for (const auto &entry : kMappings) {
            if (entry.Event != event)
                continue;
            const auto found = m_MapScripts.find(std::string(entry.Name));
            if (found == m_MapScripts.end())
                return;
            CKBehavior *script = BML::Engine::Borrow(c, found->second).ValueOr(nullptr);
            if (!script)
                return;
            auto engine = BML::Engine::BorrowContext(c);
            if (!engine)
                return;
            CKBeObject *obj = script->GetOwner();
            CKScene *scene = engine.Value()->GetCurrentScene();
            scene->Activate(obj, false);
            scene->Activate(script, true);
            return;
        }
    });
}
