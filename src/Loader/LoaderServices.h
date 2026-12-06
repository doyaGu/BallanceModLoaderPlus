#ifndef BML_LOADER_SERVICES_H
#define BML_LOADER_SERVICES_H

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>

#include "BML/Behavior.hpp"
#include "CKAll.h"

#include "Config/Config.h"
#include "Console/Console.h"
#include "CustomMaps/CustomMaps.h"
#include "Gameplay/GameEventHooks.h"
#include "Gameplay/GameplayTweaks.h"
#include "HUD/HUDRuntime.h"
#include "Logging/Logger.h"
#include "ModMenu/ModMenu.h"
#include "ModMenu/ModsMenuEntry.h"

class ModContext;
struct FontCommandContext;

namespace BML {

// Owns and orchestrates the Loader's built-in runtime services and BML.cfg settings.
class LoaderServices final {
public:
    explicit LoaderServices(ModContext &context);

    ::Config &GetConfig() noexcept { return *m_Config; }
    const ::Config &GetConfig() const noexcept { return *m_Config; }
    bool HasConfig() const noexcept { return m_ConfigLoaded; }
    CustomMaps &Maps() noexcept { return m_CustomMaps; }

    bool Start();
    bool Stop();

    void OnLoadObject(const char *filename);
    void OnLoadScript(CKBehavior *script);
    void OnProcess();
    void OnUiDraw();
    void OnPlayerRender();
    void OnModifyConfig(const char *category, const char *key, Property *prop);

    void OnPreStartMenu();
    void OnPostStartMenu();
    void OnExitGame();
    void OnPreLoadLevel();
    void OnStartLevel();
    void OnPostExitLevel();
    void OnPauseLevel();
    void OnUnpauseLevel();
    void OnBallNavActive();
    void OnCounterActive();
    void OnCounterInactive();

    void AddIngameMessage(const char *msg);
    void ClearIngameMessages();

    void OpenModsMenu();
    void CloseModsMenu();
    bool CloseModsMenuForShutdown() noexcept;

    void OpenMapMenu();
    void CloseMapMenu();

    void ApplyFrameRateSettings();
    void AdjustFrameRate(bool sync = false, float limit = 60.0f);

    int GetHUD();
    int GetConfiguredHUD() const;
    int GetEffectiveHUD() const;
    void SetHUD(int mode);

    bool SetHUDElementOverride(std::string_view ownerId, int elementBit, bool visible);
    bool ClearHUDElementOverride(std::string_view ownerId, int elementBit);
    void ClearOwnerHUDOverrides(std::string_view ownerId);

    void StartSRTimer();
    void PauseSRTimer();
    void ResetSRTimer();
    float GetSRTime() const;

private:
    enum ApplyWhen : unsigned {
        OnDemand = 0,
        Startup = 1U << 0,
        OnChange = 1U << 1,
        OnLevelInit = 1U << 2,
    };

    struct Setting {
        const char *category;
        const char *key;
        Property *LoaderServices::*property;
        void (*apply)(LoaderServices &services, Property *property);
        unsigned when;
        bool requiresIngame;
    };

    static const Setting *GetSettings(std::size_t &count);
    void BindSettings();
    void ApplySettings(ApplyWhen when);
    void ApplySetting(const Setting &setting, Property *property);

    void InitConfigs();
    void InitGUI();
    void StartFeatures();
    bool StopFeatures();
    FontCommandContext GetFontCommandContext() const;
    void ConfigureUiFonts();
    void RefreshFontChoices();
    static void ApplyUiFontSetting(LoaderServices &services, Property *property);
    static void ApplyUnlockFrameRateSetting(LoaderServices &services, Property *property);
    static void ApplyFrameRateLimitSetting(LoaderServices &services, Property *property);
    static void ApplyWidescreenSetting(LoaderServices &services, Property *property);

    void OnEditScript_Menu_MenuInit(CKBehavior *script);
    void AcquireGameFonts();

    void OnUiDraw_Menu();

    void BindGameplayTimer(CKBehavior *script);
    void UnbindGameplayTimer();
    CKBehavior *GetGameplayTimer() const;
    static int ExecuteGameplayTimer(const CKBehaviorContext &context);

    ModContext &m_Context;
    Logger m_Logger{"BML"};
    std::unique_ptr<::Config> m_Config;
    ModMenu m_Menu;

    CKContext *m_CKContext = nullptr;
    CKTimeManager *m_TimeManager = nullptr;
    CK_ID m_GameplayTimer = 0;
    CKBEHAVIORFCT m_GameplayTimerFunction = nullptr;
    static std::unordered_map<CKContext *, LoaderServices *> s_GameplayTimerOwners;

    HUDRuntime m_HUD;
    CustomMaps m_CustomMaps;
    GameEventHooks m_GameEventHooks;
    GameplayTweaks m_GameplayTweaks;
    Console m_Console;
    Behavior::Session m_Behavior;
    ModsMenuEntry m_ModsMenuEntry;

    std::string m_ImGuiIniFilename;
    std::string m_ImGuiLogFilename;

    bool m_Started = false;
    bool m_AnsiProviderSet = false;
    bool m_ConfigLoaded = false;
    bool m_GuiInited = false;
    enum class Feature { None, Maps, Events, Tweaks, Console, Hud, Commands, Capabilities };
    Feature m_Feature = Feature::None;

#ifndef NDEBUG
    bool m_ShowImGuiDemo = false;
#endif

    Property *m_FontFilename = nullptr;
    Property *m_FontSize = nullptr;
    Property *m_FontFallbacks = nullptr;
    Property *m_FontFallbackSize = nullptr;
    Property *m_UseSystemFontFallbacks = nullptr;
    Property *m_EnableIniSettings = nullptr;

    Property *m_UnlockFPS = nullptr;
    Property *m_FPSLimit = nullptr;
    Property *m_WidescreenFix = nullptr;
};

} // namespace BML

#endif // BML_LOADER_SERVICES_H
