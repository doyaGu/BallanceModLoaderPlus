#ifndef BML_HUDRUNTIME_H
#define BML_HUDRUNTIME_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "BML/Types.h"
#include "CKTypes.h"
#include "HUD/FpsCounter.h"
#include "HUD/HUD.h"
#include "HUD/SRTimer.h"

class ModContext;
class Config;
class Property;
class HUDCommand;

enum HudTypes {
    HUD_TITLE = 1,
    HUD_FPS = 2,
    HUD_SR = 4,
};

class HUDRuntime {
public:
    void InitConfig(Config &config);
    void ApplyConfig();
    bool OnModifyConfig(const char *category, const char *key, Property *property);

    void OnLoad(ModContext &bml);
    void OnUnload();
    void OnLoadScript(CKBehavior &script);
    void OnTick(uint32_t gameTick, float gameDeltaMilliseconds);
    void OnUiDraw();
    void OnRenderFrame();

    void OnMenuStart();
    void OnLevelStart();
    void OnLevelExit();

    // Persistent configured HUD bitmask (writes ShowTitle/ShowFPS/ShowSRTimer config only).
    int GetConfiguredMode() const;
    int GetEffectiveMode() const;
    int GetMode() const { return GetConfiguredMode(); }
    void SetMode(int mode);

    // Owner-scoped temporary visibility overrides. Never write persistent config.
    // The last active override set on a given element bit wins; clearing or owner
    // unload restores the previous active override or the configured value.
    bool SetElementOverride(std::string_view ownerId, int elementBit, bool visible);
    bool ClearElementOverride(std::string_view ownerId, int elementBit);
    void ClearOwnerOverrides(std::string_view ownerId);
    void ClearAllOverrides();

    void OnGameplayClockActivity(bool active);
    void StartSRTimer();
    void PauseSRTimer();
    void ResetSRTimer();
    float GetSRTime() const;

private:
    friend class HUDCommand;

    struct VisibilityOverride {
        std::string OwnerId;
        bool Visible = false;
        uint64_t Seq = 0;
    };

    static int BitIndexForElement(int elementBit) noexcept;
    bool ResolveEffectiveBit(int elementBit) const noexcept;
    void RefreshEffectiveVisibility();

    HUD &GetWindow() { return m_Window; }
    void SetFPSUpdateFrequency(uint32_t frames);

    enum ApplyWhen : unsigned {
        Startup = 1U << 0,
        OnChange = 1U << 1,
        OnLevelInit = 1U << 2,
    };

    struct Setting {
        const char *key;
        Property *HUDRuntime::*property;
        void (*apply)(HUDRuntime &hud, Property *property);
        unsigned when;
        bool requiresIngame;
    };

    static const Setting *GetSettings(size_t &count);
    void ApplySettings(ApplyWhen when);
    void ApplySetting(const Setting &setting, Property *property, bool levelStarting = false);

    void UpdateFPSDisplay();
    void UpdateTimerDisplay();
    void UnbindGameplayTimer();
    CKBehavior *GetGameplayTimer() const;
    static int ExecuteGameplayTimer(const CKBehaviorContext &context);
    void UpdateGameplayTimer(unsigned inputs, float deltaTimeMs);
    void UpdateSRTimerDisplay();
    void UpdateSRTimerFade();
    void UpdateCheatState(bool cheatEnabled);

    ModContext *m_BML = nullptr;
    HUD m_Window;
    FpsCounter m_FPSCounter;
    SRTimer m_SRTimer;
    BML_ObjectRef m_GameplayTimer{};
    CKBEHAVIORFCT m_GameplayTimerFunction = nullptr;
    static std::unordered_map<CKContext *, HUDRuntime *> s_GameplayTimerOwners;
    bool m_LastCheatState = false;
    bool m_InLevel = false;
    uint64_t m_NextOverrideSeq = 0;
    std::array<std::vector<VisibilityOverride>, 3> m_Overrides;

    std::shared_ptr<HUDElement> m_TitleElement;
    std::shared_ptr<HUDElement> m_FPSElement;
    std::shared_ptr<HUDElement> m_SRElement;
    std::shared_ptr<HUDElement> m_CheatElement;

    Property *m_ShowTitle = nullptr;
    Property *m_ShowFPS = nullptr;
    Property *m_ShowSRTimer = nullptr;
    Property *m_FPSUpdateFrequency = nullptr;
};

#endif // BML_HUDRUNTIME_H
