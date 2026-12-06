#include "Loader/LoaderServices.h"

#include <algorithm>
#include <bitset>
#include <cstring>
#include <exception>
#include <memory>
#include <stdexcept>
#include <vector>

#include "AngelScript/ScriptCommand.h"
#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/ScriptDevToolsService.h"
#endif
#include "Api/BuiltinCapabilities.h"
#include "BML/Guids/TT_Toolbox_RT.h"
#include "BML/Version.h"
#include "CKBehaviorPrototype.h"
#include "Config/BMLConfigMigration.h"
#include "Diagnostics/BMLCommand.h"
#include "Gameplay/CheatCommand.h"
#include "HUD/HUDCommand.h"
#include "Loader/ModContext.h"
#include "Loader/ModLoader.h"
#include "PathUtils.h"
#include "StringUtils.h"
#include "UI/AnsiPalette.h"
#include "UI/BuiHost.h"
#include "UI/FontCommand.h"
#include "UI/FontRuntime.h"
#include "UI/GameFontCatalog.h"
#include "UI/Overlay.h"
#include "UI/PaletteCommand.h"
#if BML_ENABLE_UI_AUTOMATION
#include "player/UiAutomation.h"
#endif

namespace BML {
namespace Ui = BML::UI;

namespace {

constexpr std::size_t GameFontRoleCount = static_cast<std::size_t>(GameFont::Count);
using BoundGameFontRoles = std::bitset<GameFontRoleCount>;

void SetChoiceEditor(Property *property, const std::vector<std::string> &choices) {
    if (!property)
        return;

    std::vector<const char *> values;
    values.reserve(choices.size());
    for (const std::string &choice : choices)
        values.push_back(choice.c_str());
    if (!ConfigMetadata::SetChoices(property, values.data(), values.size()))
        return;
    ConfigMetadata::SetEditor(
        property, choices.empty() ? BML_CONFIG_EDITOR_DEFAULT
                                  : BML_CONFIG_EDITOR_CHOICE);
}

void ConfigureFontChoiceEditors(Property *primary, Property *fallbacks,
                                const Ui::FontRuntime *runtime) {
    std::vector<std::string> catalog = runtime
        ? runtime->ListLoaderFaces()
        : std::vector<std::string>();

    SetChoiceEditor(primary, catalog);

    std::vector<std::string> fallbackChoices;
    fallbackChoices.reserve(catalog.size() + 1);
    fallbackChoices.emplace_back();
    for (const std::string &face : catalog) {
        if (face.find(';') == std::string::npos)
            fallbackChoices.push_back(face);
    }
    SetChoiceEditor(fallbacks, fallbackChoices);
}

void CollectGameFontRoles(const Behavior::Graph &graph,
                          GameFontCatalog &catalog,
                          BoundGameFontRoles &boundRoles) {
    for (const Behavior::Node node : graph.Nodes()) {
        if (node.Index() < 0)
            continue;
        if (node.Name() == "TT CreateFontEx") {
            auto runtimeName = graph.Read(node.Pin(0));
            auto font = graph.Read(node.Pout(0));
            const auto *name = runtimeName
                ? std::get_if<std::string>(&runtimeName->Data) : nullptr;
            const auto *handle = font
                ? std::get_if<std::int32_t>(&font->Data) : nullptr;
            GameFont role = GameFont::None;
            if (name && handle && catalog.Bind(*name, *handle, &role))
                boundRoles.set(static_cast<std::size_t>(role));
        }

        if (!node.IsGraph())
            continue;
        auto nested = graph.Inspect(node);
        if (nested)
            CollectGameFontRoles(nested.Value(), catalog, boundRoles);
    }
}

} // namespace

std::unordered_map<CKContext *, LoaderServices *> LoaderServices::s_GameplayTimerOwners;

LoaderServices::LoaderServices(ModContext &context)
    : m_Context(context),
      m_Config("BML", "Ballance Mod Loader", BML_VERSION),
      m_Menu(context) {}

const LoaderServices::Setting *LoaderServices::GetSettings(std::size_t &count) {
    static const Setting settings[] = {
        {"GUI", "FontFilename", &LoaderServices::m_FontFilename, &LoaderServices::ApplyUiFontSetting, Startup | OnChange, false},
        {"GUI", "FontSize", &LoaderServices::m_FontSize, &LoaderServices::ApplyUiFontSetting, Startup | OnChange, false},
        {"GUI", "FontFallbacks", &LoaderServices::m_FontFallbacks, &LoaderServices::ApplyUiFontSetting, Startup | OnChange, false},
        {"GUI", "FontFallbackSize", &LoaderServices::m_FontFallbackSize, &LoaderServices::ApplyUiFontSetting, Startup | OnChange, false},
        {"GUI", "UseSystemFontFallbacks", &LoaderServices::m_UseSystemFontFallbacks, &LoaderServices::ApplyUiFontSetting, Startup | OnChange, false},
        {"GUI", "EnableIniSettings", &LoaderServices::m_EnableIniSettings, nullptr, OnDemand, false},

        {"Graphics", "UnlockFrameRate", &LoaderServices::m_UnlockFPS, &LoaderServices::ApplyUnlockFrameRateSetting, OnChange | OnLevelInit, false},
        {"Graphics", "SetMaxFrameRate", &LoaderServices::m_FPSLimit, &LoaderServices::ApplyFrameRateLimitSetting, OnChange, false},
        {"Graphics", "WidescreenFix", &LoaderServices::m_WidescreenFix, &LoaderServices::ApplyWidescreenSetting, Startup | OnChange, false},
    };
    static_assert(sizeof(settings) / sizeof(settings[0]) == 9,
                  "Every LoaderServices-owned config property must have one settings-table entry");

    count = sizeof(settings) / sizeof(settings[0]);
    return settings;
}

void LoaderServices::BindSettings() {
    std::size_t count = 0;
    const Setting *settings = GetSettings(count);
    for (std::size_t i = 0; i < count; ++i)
        this->*settings[i].property = m_Config.GetProperty(settings[i].category, settings[i].key);
}

void LoaderServices::ApplySetting(const Setting &setting, Property *property) {
    if (!setting.apply || !property)
        return;
    if (setting.requiresIngame && !m_Context.IsIngame())
        return;

    setting.apply(*this, property);
}

void LoaderServices::ApplySettings(ApplyWhen when) {
    std::size_t count = 0;
    const Setting *settings = GetSettings(count);
    for (std::size_t i = 0; i < count; ++i) {
        if ((settings[i].when & static_cast<unsigned>(when)) == 0)
            continue;
        ApplySetting(settings[i], this->*settings[i].property);
    }
}

void LoaderServices::FlushConfig(bool saveAll, bool dispatchNotifications) {
    const std::vector<::Config::PendingNotification> notifications = m_Config.TakePendingNotifications();
    if (dispatchNotifications) {
        for (const auto &notification : notifications) {
            OnModifyConfig(notification.Category.c_str(),
                           notification.Key.c_str(),
                           notification.ChangedProperty);
        }
    }

    if (!m_Config.TakeSaveRequest(saveAll))
        return;

    try {
        if (!m_Context.SaveConfig(&m_Config, false)) {
            m_Logger.Error("Failed to save Loader config (error %lu)",
                           static_cast<unsigned long>(m_Config.GetSaveError()));
        }
    } catch (const std::exception &e) {
        m_Logger.Error("Exception while saving Loader config: %s", e.what());
    } catch (...) {
        m_Logger.Error("Unknown exception while saving Loader config");
    }
}

bool LoaderServices::Start() {
    if (m_Started)
        return true;
    if (m_Context.LoaderContextHandle() == 0) {
        m_Logger.Error("Cannot start LoaderServices before the BML owner is registered");
        return false;
    }

    try {
        m_CKContext = m_Context.GetCKContext();
        m_TimeManager = m_CKContext ? m_CKContext->GetTimeManager() : nullptr;

        auto behavior = Behavior::Session::Open(m_Context.LoaderContextHandle());
        if (behavior)
            m_Behavior = std::move(behavior).Value();
        else
            m_Logger.Warn("Behavior authoring is unavailable to Loader services: %s",
                          behavior.GetStatus().Message.empty()
                              ? "could not open the BML session"
                              : behavior.GetStatus().Message.c_str());

        AnsiPalette::SetLoaderDirProvider(
            [path = utils::Utf8ToUtf16(m_Context.GetDirectoryUtf8(BML_DIR_LOADER))] {
                return path;
            });
        m_AnsiProviderSet = true;

        (void) m_Context.LoadConfig(&m_Config);
        InitConfigs();
        m_ConfigLoaded = true;
        ApplySettings(Startup);
        m_HUD.ApplyConfig();
        m_Console.ApplyConfig();
        m_CustomMaps.ApplyConfig();

        m_GuiInited = true;
        InitGUI();

        StartFeatures();
        m_Started = true;
        return true;
    } catch (const std::exception &e) {
        m_Logger.Error("Failed to start LoaderServices: %s", e.what());
    } catch (...) {
        m_Logger.Error("Failed to start LoaderServices due to an unknown exception.");
    }
    return false;
}

bool LoaderServices::Stop() {
    if (!m_Started && m_Feature == Feature::None && !m_GuiInited && !m_AnsiProviderSet &&
        !m_ConfigLoaded && !m_Behavior && !m_CKContext) {
        return true;
    }

#if BML_ENABLE_UI_AUTOMATION
    UiAutomation::Shutdown();
#endif
    if (!StopFeatures())
        return false;

    if (m_AnsiProviderSet) {
        AnsiPalette::SetLoaderDirProvider({});
        m_AnsiProviderSet = false;
    }

    m_Behavior.Reset();

    if (m_GuiInited) {
        {
            Overlay::ImGuiContextScope imguiScope;
            if (imguiScope.IsActive()) {
                if (m_EnableIniSettings && m_EnableIniSettings->GetBoolean() &&
                    !m_ImGuiIniFilename.empty()) {
                    ImGui::SaveIniSettingsToDisk(m_ImGuiIniFilename.c_str());
                }
                ImGui::GetIO().LogFilename = nullptr;
            }
        }
        BuiHost::CleanupResources(m_CKContext);
        m_GuiInited = false;
    }

    m_TimeManager = nullptr;
    m_CKContext = nullptr;
    if (m_ConfigLoaded) {
        FlushConfig(false, false);
        m_ConfigLoaded = false;
    }
    m_Started = false;
    return true;
}

void LoaderServices::StartFeatures() {
    using FaultPoint = ModContext::LifecycleFaultPoint;
    const auto check = [this](FaultPoint point) {
        if (m_Context.ConsumeFaultForTest(point))
            throw std::runtime_error("injected LoaderServices feature start failure");
    };
    const char *gameDir = m_Context.GetDirectoryUtf8(BML_DIR_GAME);
    const char *loaderDir = m_Context.GetDirectoryUtf8(BML_DIR_LOADER);
    const char *tempDir = m_Context.GetDirectoryUtf8(BML_DIR_TEMP);
    m_Feature = Feature::Maps;
    m_CustomMaps.OnLoad(m_Context, m_Logger,
                        gameDir ? std::string(gameDir) : std::string(),
                        loaderDir ? std::string(loaderDir) : std::string(),
                        tempDir ? std::string(tempDir) : std::string());
    check(FaultPoint::StartAfterMaps);
    m_Feature = Feature::Events;
    m_GameEventHooks.OnLoad(m_Context, m_Logger);
    check(FaultPoint::StartAfterGameEvents);
    m_Feature = Feature::Tweaks;
    m_GameplayTweaks.OnLoad(m_Context, m_Logger);
    check(FaultPoint::StartAfterGameplayTweaks);
    m_Feature = Feature::Console;
    m_Console.OnLoad(m_Context, m_Context.GetCommandContext(), m_Logger);
    check(FaultPoint::StartAfterConsole);
    m_Feature = Feature::Hud;
    m_HUD.OnLoad(m_Context);
    check(FaultPoint::StartAfterHud);
    m_Feature = Feature::Commands;
    m_Context.RegisterCommand(std::make_unique<BMLCommand>(&m_Context));
    m_Context.RegisterCommand(std::make_unique<FontCommand>(GetFontCommandContext()));
    m_Context.RegisterCommand(std::make_unique<CheatCommand>());
    m_Context.RegisterCommand(std::make_unique<HUDCommand>(&m_HUD));
    m_Context.RegisterCommand(std::make_unique<PaletteCommand>());
    m_Context.RegisterCommand(std::make_unique<ScriptCommand>());
    check(FaultPoint::StartAfterBuiltinCommands);
    m_Feature = Feature::Capabilities;
    RegisterBuiltinCapabilities(m_Context, m_Logger);
    check(FaultPoint::StartAfterBuiltinCapabilities);
}

bool LoaderServices::StopFeatures() try {
    // The command set also contains Console callbacks that borrow its state.
    if (m_Feature >= Feature::Console && !m_Context.RetireCallbackCommands(&m_Context))
        return false;

    switch (m_Feature) {
    case Feature::Capabilities:
        UnregisterBuiltinCapabilities(m_Context);
        m_Feature = Feature::Commands;
        [[fallthrough]];
    case Feature::Commands:
        m_ModsMenuEntry.Unload();
        m_Feature = Feature::Hud;
        [[fallthrough]];
    case Feature::Hud:
        UnbindGameplayTimer();
        m_HUD.OnUnload();
        m_Feature = Feature::Console;
        [[fallthrough]];
    case Feature::Console:
        m_Console.OnUnload();
        m_Feature = Feature::Tweaks;
        [[fallthrough]];
    case Feature::Tweaks:
        m_GameplayTweaks.OnUnload();
        m_Feature = Feature::Events;
        [[fallthrough]];
    case Feature::Events:
        m_GameEventHooks.OnUnload();
        m_Feature = Feature::Maps;
        [[fallthrough]];
    case Feature::Maps:
        if (!m_CustomMaps.OnUnload())
            return false;
        m_Feature = Feature::None;
        [[fallthrough]];
    case Feature::None:
        return true;
    }
    return false;
} catch (const std::exception &error) {
    m_Logger.Error("Could not stop a Loader feature: %s", error.what());
    return false;
} catch (...) {
    m_Logger.Error("Could not stop a Loader feature.");
    return false;
}

void LoaderServices::OnLoadObject(const char *filename) {
    if (!filename)
        return;
    m_CustomMaps.OnLoadObject(filename);

    if (!std::strcmp(filename, "3D Entities\\Menu.nmo")) {
        BuiHost::InitSounds(m_CKContext);
    }
}

void LoaderServices::OnLoadScript(CKBehavior *script) {
    if (!script)
        return;
    m_CustomMaps.OnLoadScript(script);

    const char *name = script->GetName();
    if (!name)
        return;

    if (!std::strcmp(name, "Gameplay_Energy"))
        BindGameplayTimer(script);

    if (!std::strcmp(name, "Menu_Init"))
        OnEditScript_Menu_MenuInit(script);

    if (!std::strcmp(name, "Menu_Options"))
        m_ModsMenuEntry.Load(m_Behavior, script, m_Context, m_Logger);
}

void LoaderServices::BindGameplayTimer(CKBehavior *script) {
    for (int index = 0; index < script->GetSubBehaviorCount(); ++index) {
        CKBehavior *timer = script->GetSubBehavior(index);
        if (!timer || timer->GetPrototypeGuid() != TT_TOOLBOX_RT_TT_TIMER)
            continue;
        CKBEHAVIORFCT function = timer->GetFunction();
        if (!function || function == &ExecuteGameplayTimer)
            return;
        UnbindGameplayTimer();
        if (!s_GameplayTimerOwners.try_emplace(m_CKContext, this).second)
            return;
        m_GameplayTimer = timer->GetID();
        m_GameplayTimerFunction = function;
        timer->SetFunction(&ExecuteGameplayTimer);
        return;
    }
}

CKBehavior *LoaderServices::GetGameplayTimer() const {
    if (!m_GameplayTimer || !m_CKContext)
        return nullptr;
    auto *timer = CKBehavior::Cast(m_CKContext->GetObject(m_GameplayTimer));
    return timer && timer->GetFunction() == &ExecuteGameplayTimer ? timer : nullptr;
}

void LoaderServices::UnbindGameplayTimer() {
    if (auto *timer = GetGameplayTimer())
        timer->SetFunction(m_GameplayTimerFunction);
    if (m_GameplayTimer)
        s_GameplayTimerOwners.erase(m_CKContext);
    m_GameplayTimer = 0;
    m_GameplayTimerFunction = nullptr;
}

int LoaderServices::ExecuteGameplayTimer(const CKBehaviorContext &context) {
    const auto owner = s_GameplayTimerOwners.find(context.Context);
    LoaderServices *services = owner != s_GameplayTimerOwners.end() ? owner->second : nullptr;
    if (!services || services->m_GameplayTimer != context.Behavior->GetID()) {
        auto *prototype = context.Behavior->GetPrototype();
        CKBEHAVIORFCT function = prototype ? prototype->GetFunction() : nullptr;
        return function && function != &ExecuteGameplayTimer ? function(context) : CKBR_OK;
    }

    // Observe the inputs before TT_Timer consumes them. Running on this node
    // also preserves the order if the graph invokes it twice in one CK tick.
    unsigned inputs = 0;
    for (int index = 0; index < 4; ++index) {
        if (context.Behavior->IsInputActive(index))
            inputs |= 1u << index;
    }
    const int result = services->m_GameplayTimerFunction(context);
    services->m_HUD.UpdateGameplayTimer(inputs, context.DeltaTime);
    return result;
}

void LoaderServices::OnProcess() {
    m_ModsMenuEntry.OnProcess();
    if (m_TimeManager) {
        m_HUD.OnTick(m_TimeManager->GetMainTickCount(),
                     m_TimeManager->GetLastDeltaTime(), GetGameplayTimer() != nullptr);
    }
    m_CustomMaps.OnTick();
}

void LoaderServices::OnUiDraw() {
    m_HUD.OnUiDraw();
    OnUiDraw_Menu();
    if (Overlay::IsCurrentFrameCorrupted())
        return;
    m_Console.OnUiDraw();
#if BML_ENABLE_ANGELSCRIPT
    if (auto *tools = m_Context.GetModLoader().GetScriptDevTools())
        tools->RenderPanel();
#endif

#ifndef NDEBUG
    if (ImGui::IsKeyChordPressed(ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_F5))
        m_ShowImGuiDemo = !m_ShowImGuiDemo;
    if (m_ShowImGuiDemo)
        ImGui::ShowDemoWindow(&m_ShowImGuiDemo);
#endif
}

void LoaderServices::OnPlayerRender() {
    m_HUD.OnRenderFrame();
}

void LoaderServices::OnModifyConfig(const char *category, const char *key, Property *prop) {
    if (!prop)
        return;

    if (m_Console.OnModifyConfig(category, key, prop))
        return;

    if (m_HUD.OnModifyConfig(category, key, prop))
        return;

    if (m_CustomMaps.OnModifyConfig(category, key, prop))
        return;

    if (m_GameplayTweaks.OnModifyConfig(category, key, prop))
        return;

    std::size_t count = 0;
    const Setting *settings = GetSettings(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Setting &setting = settings[i];
        if ((setting.when & OnChange) == 0 || this->*setting.property != prop)
            continue;
        if (!utils::CStringEqual(setting.category, category) || !utils::CStringEqual(setting.key, key))
            continue;

        ApplySetting(setting, prop);
        return;
    }
}

void LoaderServices::OnPreStartMenu() {
    m_Console.CloseCommandBar();
    m_HUD.OnMenuStart();
}

void LoaderServices::OnPostStartMenu() {
    ApplyFrameRateSettings();
    m_CustomMaps.OnPostStartMenu();
#if BML_ENABLE_UI_AUTOMATION
    // The Player acceptance suite must exercise the shipped start-up flow.
    // Starting here also guarantees that production ImGui frames are live
    // before the Test Engine begins driving application windows.
    UiAutomation::Start(m_Context);
#endif
}

void LoaderServices::OnExitGame() {
    m_CustomMaps.OnExitGame();
    m_GameplayTweaks.OnExitGame();
#ifndef NDEBUG
    m_ShowImGuiDemo = false;
#endif
}

void LoaderServices::OnPreLoadLevel() {
    m_Console.CloseCommandBar();
}

void LoaderServices::OnStartLevel() {
    ApplySettings(OnLevelInit);

    if (!GetGameplayTimer())
        ResetSRTimer();
    m_HUD.OnLevelStart();
    m_CustomMaps.OnStartLevel();
#if BML_ENABLE_UI_AUTOMATION
    UiAutomation::OnStartLevel();
#endif
}

void LoaderServices::OnPostExitLevel() {
    m_HUD.OnLevelExit();
}

void LoaderServices::OnBallNavActive() {
#if BML_ENABLE_UI_AUTOMATION
    UiAutomation::OnBallNavActive();
#endif
}

void LoaderServices::OnPauseLevel() {
    if (!GetGameplayTimer())
        PauseSRTimer();
}

void LoaderServices::OnUnpauseLevel() {
    if (!GetGameplayTimer())
        StartSRTimer();
}

void LoaderServices::OnCounterActive() {
    if (!GetGameplayTimer())
        StartSRTimer();
}

void LoaderServices::OnCounterInactive() {
    if (!GetGameplayTimer())
        PauseSRTimer();
}

void LoaderServices::AddIngameMessage(const char *msg) {
    m_Console.AddMessage(msg);
}

void LoaderServices::ClearIngameMessages() {
    m_Console.ClearMessages();
}

void LoaderServices::OpenModsMenu() {
    if (!m_Menu.IsOpen())
        RefreshFontChoices();
    if (!m_Menu.Open())
        m_Logger.Error("Cannot open the Mods menu route");
}

void LoaderServices::CloseModsMenu() {
    m_Menu.Close();
}

bool LoaderServices::CloseModsMenuForShutdown() noexcept {
    return m_Menu.CloseForShutdown();
}

void LoaderServices::OpenMapMenu() {
    m_CustomMaps.Open();
}

void LoaderServices::CloseMapMenu() {
    m_CustomMaps.Close();
}

void LoaderServices::ApplyFrameRateSettings() {
    if (m_UnlockFPS && m_UnlockFPS->GetBoolean()) {
        AdjustFrameRate(false, 0);
    } else if (m_FPSLimit) {
        int val = m_FPSLimit->GetInteger();
        if (val > 0)
            AdjustFrameRate(false, static_cast<float>(val));
        else
            AdjustFrameRate(true);
    }
}

void LoaderServices::AdjustFrameRate(bool sync, float limit) {
    if (!m_TimeManager)
        return;
    if (sync) {
        m_TimeManager->ChangeLimitOptions(CK_FRAMERATE_SYNC);
    } else if (limit > 0) {
        m_TimeManager->ChangeLimitOptions(CK_FRAMERATE_LIMIT);
        m_TimeManager->SetFrameRateLimit(limit);
    } else {
        m_TimeManager->ChangeLimitOptions(CK_FRAMERATE_FREE);
    }
}

int LoaderServices::GetHUD() {
    return m_HUD.GetConfiguredMode();
}

int LoaderServices::GetConfiguredHUD() const {
    return m_HUD.GetConfiguredMode();
}

int LoaderServices::GetEffectiveHUD() const {
    return m_HUD.GetEffectiveMode();
}

void LoaderServices::SetHUD(int mode) {
    m_HUD.SetMode(mode);
}

bool LoaderServices::SetHUDElementOverride(std::string_view ownerId, int elementBit, bool visible) {
    return m_HUD.SetElementOverride(ownerId, elementBit, visible);
}

bool LoaderServices::ClearHUDElementOverride(std::string_view ownerId, int elementBit) {
    return m_HUD.ClearElementOverride(ownerId, elementBit);
}

void LoaderServices::ClearOwnerHUDOverrides(std::string_view ownerId) {
    m_HUD.ClearOwnerOverrides(ownerId);
}

void LoaderServices::InitConfigs() {
    if (!MigrateBMLConfig(m_Config.GetLoadedValues()))
        m_Logger.Warn(
            "Some 0.3.13 font paths need manual selection; use the font command to choose fonts.");

    BindSettings();
    m_HUD.InitConfig(m_Config);
    m_Console.InitConfig(m_Config);
    m_CustomMaps.InitConfig(m_Config);
    m_GameplayTweaks.InitConfig(m_Config);

    m_Config.SetCategoryComment("GUI", "GUI Settings");

    m_FontFilename->SetComment(
        "Primary UI font. Add TTF/OTF/TTC files to ModLoader\\Fonts; use the font command for explicit paths.");
    m_FontFilename->SetDefaultString(Ui::DefaultPrimaryFont);

    m_FontSize->SetComment("Logical UI font size at a 1200-pixel viewport height (8-96).");
    m_FontSize->SetDefaultFloat(Ui::DefaultFontReferenceSize);

    m_FontFallbacks->SetComment(
        "Optional fallback UI fonts. The menu selects one file; use the font fallback command for an ordered list.");
    m_FontFallbacks->SetDefaultString(Ui::DefaultFallbackFont);
    RefreshFontChoices();

    m_FontFallbackSize->SetComment("Logical size of fallback UI fonts at a 1200-pixel viewport height (8-96).");
    m_FontFallbackSize->SetDefaultFloat(Ui::DefaultFallbackReferenceSize);

    m_UseSystemFontFallbacks->SetComment("Use Windows symbol and emoji fonts after configured fonts.");
    m_UseSystemFontFallbacks->SetDefaultBoolean(true);

    m_EnableIniSettings->SetComment("Enable loading and saving ImGui settings.");
    m_EnableIniSettings->SetDefaultBoolean(true);

    m_Config.SetCategoryComment("Graphics", "Graphics Settings");

    m_UnlockFPS->SetComment("Unlock Frame Rate Limitation");
    m_UnlockFPS->SetDefaultBoolean(false);

    m_FPSLimit->SetComment("Set Frame Rate Limitation, this option will not work if frame rate is unlocked. Set to 0 will turn on VSync");
    m_FPSLimit->SetDefaultInteger(240);

    m_WidescreenFix->SetComment("Improve widescreen resolutions support");
    m_WidescreenFix->SetDefaultBoolean(false);
}

void LoaderServices::ConfigureUiFonts() {
    Ui::FontRuntime *runtime = m_Context.GetUiFontRuntime();
    if (!runtime)
        return;

    runtime->Configure(GetFontCommandContext().ReadProfile());
}

void LoaderServices::RefreshFontChoices() {
    ConfigureFontChoiceEditors(m_FontFilename, m_FontFallbacks, m_Context.GetUiFontRuntime());
}

FontCommandContext LoaderServices::GetFontCommandContext() const {
    FontCommandContext commandContext;
    commandContext.Runtime = m_Context.GetUiFontRuntime();
    commandContext.PrimaryFace = m_FontFilename;
    commandContext.ReferenceSize = m_FontSize;
    commandContext.FallbackFaces = m_FontFallbacks;
    commandContext.FallbackReferenceSize = m_FontFallbackSize;
    commandContext.UseWindowsFallbacks = m_UseSystemFontFallbacks;
    return commandContext;
}

void LoaderServices::ApplyUiFontSetting(LoaderServices &services, Property *) {
    services.ConfigureUiFonts();
}

void LoaderServices::ApplyUnlockFrameRateSetting(LoaderServices &services, Property *) {
    services.ApplyFrameRateSettings();
}

void LoaderServices::ApplyFrameRateLimitSetting(LoaderServices &services, Property *property) {
    if (services.m_UnlockFPS && services.m_UnlockFPS->GetBoolean())
        return;

    const int limit = property->GetInteger();
    if (limit > 0)
        services.AdjustFrameRate(false, static_cast<float>(limit));
    else
        services.AdjustFrameRate(true);
}

void LoaderServices::ApplyWidescreenSetting(LoaderServices &services, Property *property) {
    services.m_Context.SetWidescreenFix(property->GetBoolean());
}

void LoaderServices::InitGUI() {
    {
        Overlay::ImGuiContextScope imguiScope;
        if (imguiScope.IsActive()) {
            ImGuiIO &io = ImGui::GetIO();

            io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

            const std::string path = m_Context.GetDirectoryUtf8(BML_DIR_LOADER);

            m_ImGuiIniFilename = utils::CombinePathUtf8(path, "ImGui.ini");
            m_ImGuiLogFilename = utils::CombinePathUtf8(path, "ImGui.log");
            io.LogFilename = m_ImGuiLogFilename.c_str();

            if (m_EnableIniSettings && m_EnableIniSettings->GetBoolean()) {
                if (utils::FileExistsUtf8(m_ImGuiIniFilename)) {
                    ImGui::LoadIniSettingsFromDisk(m_ImGuiIniFilename.c_str());
                }
            }
        }
    }

    BuiHost::InitTextures(m_CKContext);
    BuiHost::InitMaterials(m_CKContext);
}

void LoaderServices::OnEditScript_Menu_MenuInit(CKBehavior *) {
    m_Context.AddTimer(static_cast<CKDWORD>(1), [this]() { AcquireGameFonts(); });
}

void LoaderServices::AcquireGameFonts() {
    m_Logger.Info("Acquire Game Fonts");
    GameFontCatalog &catalog = m_Context.GetGameFonts();
    catalog.Reset();

    CKObject *obj = m_CKContext ? m_CKContext->GetObjectByNameAndClass(
        const_cast<CKSTRING>("Menu_Init"), CKCID_BEHAVIOR) : nullptr;
    CKBehavior *menuInit = CKBehavior::Cast(obj);
    if (!menuInit) {
        m_Logger.Warn("Cannot acquire Game Fonts: Menu_Init was not found");
        return;
    }

    if (!m_Behavior) {
        m_Logger.Warn("Cannot acquire Game Fonts: Behavior authoring is unavailable");
        return;
    }

    auto menu = m_Behavior.Inspect(menuInit, Behavior::View::Live);
    if (!menu) {
        m_Logger.Warn("Cannot inspect Menu_Init while acquiring Game Fonts: %s",
                      menu.GetStatus().Message.c_str());
        return;
    }
    auto fontsNode = menu->Find(Behavior::Named("Fonts", 0));
    if (!fontsNode) {
        m_Logger.Warn("Cannot acquire Game Fonts: Menu_Init/Fonts was not found");
        return;
    }
    auto fonts = menu->Inspect(fontsNode.Value());
    if (!fonts) {
        m_Logger.Warn("Cannot inspect Menu_Init/Fonts while acquiring Game Fonts: %s",
                      fonts.GetStatus().Message.c_str());
        return;
    }

    BoundGameFontRoles boundRoles;
    CollectGameFontRoles(fonts.Value(), catalog, boundRoles);

    constexpr std::size_t ExpectedFontCount = GameFontRoleCount - 1;
    const std::size_t boundCount = boundRoles.count();
    if (boundCount != ExpectedFontCount) {
        m_Logger.Warn("Acquired %d of %d Game Fonts; missing roles use legacy indices",
                      static_cast<int>(boundCount),
                      static_cast<int>(ExpectedFontCount));
    }
}

void LoaderServices::OnUiDraw_Menu() {
    m_Menu.OnUiDraw();
    m_CustomMaps.OnUiDraw();
}

void LoaderServices::StartSRTimer() {
    if (m_TimeManager)
        m_HUD.StartSRTimer(m_TimeManager->GetMainTickCount());
}

void LoaderServices::PauseSRTimer() {
    m_HUD.PauseSRTimer();
}

void LoaderServices::ResetSRTimer() {
    m_HUD.ResetSRTimer();
}

float LoaderServices::GetSRTime() const {
    return m_HUD.GetSRTime();
}

} // namespace BML
