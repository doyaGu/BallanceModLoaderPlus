#include "MapScripts.h"

IMod *BMLEntry(IBML *bml) {
    return new MapScripts(bml);
}

void BMLExit(IMod *mod) {
    delete mod;
}

void MapScripts::OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                              CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                              XObjectArray *objArray, CKObject *masterObj) {
    if (isMap) {
        m_Context = BML::Context(this);
        m_MapScripts.clear();
#define FILL_MAP(FUNC) m_MapScripts[#FUNC] = {m_Context, m_BML->GetScriptByName("BML_" #FUNC)}
        FILL_MAP(OnPostLoadLevel);
        FILL_MAP(OnStartLevel);
        FILL_MAP(OnPreResetLevel);
        FILL_MAP(OnPostResetLevel);
        FILL_MAP(OnPauseLevel);
        FILL_MAP(OnUnpauseLevel);
        FILL_MAP(OnPreExitLevel);
        FILL_MAP(OnPreNextLevel);
        FILL_MAP(OnDead);
        FILL_MAP(OnPreEndLevel);
        FILL_MAP(OnPostEndLevel);
        FILL_MAP(OnCounterActive);
        FILL_MAP(OnCounterInactive);
        FILL_MAP(OnBallNavActive);
        FILL_MAP(OnBallNavInactive);
        FILL_MAP(OnCamNavActive);
        FILL_MAP(OnCamNavInactive);
        FILL_MAP(OnBallOff);
        FILL_MAP(OnPreCheckpointReached);
        FILL_MAP(OnPostCheckpointReached);
        FILL_MAP(OnLevelFinish);
        FILL_MAP(OnGameOver);
        FILL_MAP(OnExtraPoint);
        FILL_MAP(OnPreSubLife);
        FILL_MAP(OnPostSubLife);
        FILL_MAP(OnPreLifeUp);
        FILL_MAP(OnPostLifeUp);
    }
#undef FILL_MAP
}

void MapScripts::Activate(std::string_view event) {
    const auto found = m_MapScripts.find(event);
    auto *ck = m_BML->GetCKContext();
    if (found == m_MapScripts.end() || !ck || !ck->GetCurrentScene())
        return;
    auto *script = found->second.Get(m_Context, ck);
    if (!script || !script->GetOwner())
        return;
    ck->GetCurrentScene()->Activate(script->GetOwner(), false);
    ck->GetCurrentScene()->Activate(script, true);
}

void MapScripts::OnPostLoadLevel() {
    Activate("OnPostLoadLevel");
}

void MapScripts::OnStartLevel() {
    Activate("OnStartLevel");
}

void MapScripts::OnPreResetLevel() {
    Activate("OnPreResetLevel");
}

void MapScripts::OnPostResetLevel() {
    Activate("OnPostResetLevel");
}

void MapScripts::OnPauseLevel() {
    Activate("OnPauseLevel");
}

void MapScripts::OnUnpauseLevel() {
    Activate("OnUnpauseLevel");
}

void MapScripts::OnPreExitLevel() {
    Activate("OnPreExitLevel");
}

void MapScripts::OnPreNextLevel() {
    Activate("OnPreNextLevel");
}

void MapScripts::OnDead() {
    Activate("OnDead");
}

void MapScripts::OnPreEndLevel() {
    Activate("OnPreEndLevel");
}

void MapScripts::OnPostEndLevel() {
    Activate("OnPostEndLevel");
}

void MapScripts::OnCounterActive() {
    Activate("OnCounterActive");
}

void MapScripts::OnCounterInactive() {
    Activate("OnCounterInactive");
}

void MapScripts::OnBallNavActive() {
    Activate("OnBallNavActive");
}

void MapScripts::OnBallNavInactive() {
    Activate("OnBallNavInactive");
}

void MapScripts::OnCamNavActive() {
    Activate("OnCamNavActive");
}

void MapScripts::OnCamNavInactive() {
    Activate("OnCamNavInactive");
}

void MapScripts::OnBallOff() {
    Activate("OnBallOff");
}

void MapScripts::OnPreCheckpointReached() {
    Activate("OnPreCheckpointReached");
}

void MapScripts::OnPostCheckpointReached() {
    Activate("OnPostCheckpointReached");
}

void MapScripts::OnLevelFinish() {
    Activate("OnLevelFinish");
}

void MapScripts::OnGameOver() {
    Activate("OnGameOver");
}

void MapScripts::OnExtraPoint() {
    Activate("OnExtraPoint");
}

void MapScripts::OnPreSubLife() {
    Activate("OnPreSubLife");
}

void MapScripts::OnPostSubLife() {
    Activate("OnPostSubLife");
}

void MapScripts::OnPreLifeUp() {
    Activate("OnPreLifeUp");
}

void MapScripts::OnPostLifeUp() {
    Activate("OnPostLifeUp");
}
